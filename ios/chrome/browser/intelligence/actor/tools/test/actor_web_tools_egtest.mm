// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <cmath>
#import <optional>
#import <string>
#import <utility>

#import "base/strings/stringprintf.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/values.h"
#import "components/optimization_guide/proto/features/actions_data.pb.h"
#import "components/optimization_guide/proto/features/common_quality_data.pb.h"
#import "ios/chrome/browser/autofill/test/autofill_app_interface.h"
#import "ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_constants.h"
#import "ios/chrome/browser/intelligence/actor/tools/test/actor_app_interface.h"
#import "ios/chrome/browser/intelligence/actor/tools/test/actor_tools_base_test_case.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/alert_constants.h"
#import "ios/chrome/test/earl_grey/chrome_actions.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/web/public/test/element_selector.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {

// Maximum number of tab observations attempted before failing.
constexpr int kMaxTabObservationAttempts = 3;

// Verifies that the software keyboard stays hidden over
// `kWaitForUIElementTimeout`.
void AssertKeyboardStaysHidden() {
  const bool keyboard_shown = base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^{
        return [EarlGrey isKeyboardShownWithError:nil];
      });
  GREYAssertFalse(keyboard_shown,
                  @"Keyboard should remain hidden after actuation ends.");
}

}  // namespace

@interface ActorWebToolsTestCase : ActorToolsBaseTestCase
@end

@implementation ActorWebToolsTestCase

// Builds a single left-click action targeting the element matching `selector`
// in the current tab.
- (optimization_guide::proto::Action)clickActionForSelector:
    (const std::string&)selector {
  optimization_guide::proto::Action action;
  optimization_guide::proto::ClickAction* clickAction = action.mutable_click();
  clickAction->set_tab_id([ChromeEarlGrey currentTabID].intValue);
  clickAction->set_click_type(optimization_guide::proto::ClickAction::LEFT);
  clickAction->set_click_count(optimization_guide::proto::ClickAction::SINGLE);
  [self setCoordinatesOnTarget:clickAction->mutable_target()
                  withSelector:selector];
  return action;
}

#pragma mark - ClickTool Tests

// Tests that the software keyboard is dismissed when actuation begins, remains
// suppressed while the actor clicks into an `<input>`, stays hidden after
// actuation ends, and appears normally when the user taps an `<input>` again.
- (void)testClickTool_suppressesKeyboardDuringActuation {
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/multi_field_form.html")];
  [ChromeEarlGrey
      waitForWebStateContainingElement:[ElementSelector
                                           selectorWithElementID:"username"]];

  optimization_guide::proto::Action action =
      [self clickActionForSelector:"#otherstuff"];

  // Tap into the text input so the software keyboard appears.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId("username")];
  [ChromeEarlGrey waitForKeyboardToAppear];

  // Execute a click action on another `<input>` in the active tab. Starting
  // actuation transitions the tab to `kActorControlled`, and the tab remains
  // in that state while the task enters `kReflecting` after the action
  // finishes.
  GREYAssertNil([self executeAction:action], @"Action execution failed.");

  // Verify that the keyboard was dismissed and remains suppressed after
  // clicking into the input.
  [ChromeEarlGrey waitForKeyboardToDisappear];

  // Stop all tasks so actuation ends and the tab returns to `kInactive`.
  [ActorAppInterface stopAllTasks];

  // Verify that the keyboard stays hidden after actuation ends.
  AssertKeyboardStaysHidden();

  // Verify that input view suppression was lifted so tapping the input again
  // brings up the keyboard normally.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId("otherstuff")];
  [ChromeEarlGrey waitForKeyboardToAppear];
}

// Tests that actuating on a background tab does not suppress the software
// keyboard in the foreground tab.
- (void)testClickTool_backgroundTabActuationDoesNotSuppressForegroundKeyboard {
  const GURL formURL = self.testServer->GetURL("/multi_field_form.html");
  [ChromeEarlGrey loadURL:formURL];
  [ChromeEarlGrey
      waitForWebStateContainingElement:[ElementSelector
                                           selectorWithElementID:"username"]];

  // Build the click action targeting the initial tab before moving it to the
  // background.
  optimization_guide::proto::Action action =
      [self clickActionForSelector:"#otherstuff"];

  // Open a new foreground tab and focus an `<input>` so the software keyboard
  // appears.
  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey loadURL:formURL];
  [ChromeEarlGrey
      waitForWebStateContainingElement:[ElementSelector
                                           selectorWithElementID:"username"]];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId("username")];
  [ChromeEarlGrey waitForKeyboardToAppear];

  // Actuate on the background tab and verify the foreground keyboard remains
  // visible throughout actuation.
  std::string serializedAction;
  action.SerializeToString(&serializedAction);
  NSData* actionData = [NSData dataWithBytes:serializedAction.data()
                                      length:serializedAction.length()];
  __block NSError* executionError = nil;
  __block BOOL actionCompleted = NO;
  __block BOOL keyboardHiddenDuringActuation = NO;
  [ActorAppInterface executeActionWithProto:actionData
                                 completion:^(NSError* error) {
                                   executionError = error;
                                   actionCompleted = YES;
                                 }];
  BOOL success = [[GREYCondition
      conditionWithName:@"Wait for action completion"
                  block:^BOOL {
                    if (![EarlGrey isKeyboardShownWithError:nil]) {
                      keyboardHiddenDuringActuation = YES;
                    }
                    return actionCompleted;
                  }]
      waitWithTimeout:base::test::ios::kWaitForActionTimeout.InSecondsF()];
  GREYAssertTrue(success, @"Action timed out.");
  GREYAssertNil(executionError, @"Action execution failed.");
  GREYAssertFalse(keyboardHiddenDuringActuation,
                  @"Keyboard was hidden during background actuation.");
  [ChromeEarlGrey waitForKeyboardToAppear];
}

// Tests that JavaScript dialogs (`alert`, `confirm`, and `prompt`) triggered
// by an actor click are automatically canceled without displaying modal
// overlays during actuation.
- (void)testClickTool_suppressesJavaScriptDialogsDuringActuation {
  const std::string pageHTML =
      R"(
      <button id='alertButton'
              onclick='alert("Test Alert");
                       document.getElementById("status").innerText =
                           "AlertDismissed";'>
        Alert
      </button>
      <button id='confirmButton'
              onclick='const res = confirm("Test Confirm");
                       document.getElementById("status").innerText =
                           res ? "ConfirmOK" : "ConfirmCancelled";'>
        Confirm
      </button>
      <button id='promptButton'
              onclick='const res = prompt("Test Prompt", "default");
                       document.getElementById("status").innerText =
                           res === null ? "PromptCancelled" : "PromptOK";'>
        Prompt
      </button>
      <p id='status'>Ready</p>
      )";

  [ChromeEarlGrey loadURL:[self URLForHTML:pageHTML]];
  [ChromeEarlGrey waitForWebStateContainingElement:
                      [ElementSelector selectorWithElementID:"alertButton"]];

  // 1. Click the "Alert" button.
  GREYAssertNil(
      [self executeAction:[self clickActionForSelector:"#alertButton"]],
      @"Alert action failed.");
  [ChromeEarlGrey waitForWebStateContainingText:"AlertDismissed"];

  // Verify that no dialog overlay was displayed.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kJavaScriptDialogAccessibilityIdentifier)]
      assertWithMatcher:grey_nil()];

  // 2. Click the "Confirm" button.
  GREYAssertNil(
      [self executeAction:[self clickActionForSelector:"#confirmButton"]],
      @"Confirm action failed.");
  // Confirm dialog callback is auto-canceled with `false`, so status becomes
  // "ConfirmCancelled".
  [ChromeEarlGrey waitForWebStateContainingText:"ConfirmCancelled"];

  // Verify that no dialog overlay was displayed.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kJavaScriptDialogAccessibilityIdentifier)]
      assertWithMatcher:grey_nil()];

  // 3. Click the "Prompt" button.
  GREYAssertNil(
      [self executeAction:[self clickActionForSelector:"#promptButton"]],
      @"Prompt action failed.");
  // Prompt dialog callback is auto-canceled with `nil`, so status becomes
  // "PromptCancelled".
  [ChromeEarlGrey waitForWebStateContainingText:"PromptCancelled"];

  // Verify that no dialog overlay was displayed.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kJavaScriptDialogAccessibilityIdentifier)]
      assertWithMatcher:grey_nil()];
}

// Tests that the click tool successfully clicks an element using its
// coordinates.
- (void)testClickTool_clicksByCoordinates {
  const std::string buttonHTML =
      "<button onclick='this.innerText=\"Clicked\"'>Click Me</button>";

  [ChromeEarlGrey loadURL:[self URLForHTML:buttonHTML]];
  [ChromeEarlGrey waitForWebStateContainingText:"Click Me"];

  GREYAssertNil([self executeAction:[self clickActionForSelector:"button"]],
                @"Action execution failed.");

  [ChromeEarlGrey waitForWebStateContainingText:"Clicked"];
}

// Tests that `ClickTool` clicks a button inside an open shadow root by
// coordinates and propagates the composed click event to the host element.
- (void)testClickTool_clicksInOpenShadowDOMByCoordinates {
  const std::string shadowHTML = R"(
      <div id='host' style='display:inline-block;width:120px;height:48px;'
           onclick='window.hostClicked = true;'>
        <template shadowrootmode='open'>
          <button style='width:100%;height:100%;'
                  onclick='window.innerClicked = true;'>Click Me</button>
        </template>
      </div>
  )";
  [ChromeEarlGrey loadURL:[self URLForHTML:shadowHTML]];
  [ChromeEarlGrey
      waitForWebStateContainingElement:[ElementSelector
                                           selectorWithCSSSelector:"#host"]];

  optimization_guide::proto::Action action;
  optimization_guide::proto::ClickAction* clickAction = action.mutable_click();
  clickAction->set_tab_id([ChromeEarlGrey currentTabID].intValue);
  clickAction->set_click_type(optimization_guide::proto::ClickAction::LEFT);
  clickAction->set_click_count(optimization_guide::proto::ClickAction::SINGLE);

  [self setCoordinatesOnTarget:clickAction->mutable_target()
                  withSelector:"#host"];

  GREYAssertNil([self executeAction:action], @"Action execution failed.");

  base::Value result = [ChromeEarlGrey
      evaluateJavaScript:@"Boolean(window.innerClicked && window.hostClicked)"];
  GREYAssertTrue(result.GetIfBool().value_or(false),
                 @"Expected click to reach both the shadow button and host.");
}

// Tests that the click tool successfully clicks an element using its DOM node
// ID and frame token.
- (void)testClickTool_clicksByIdentifiers {
  const std::string buttonHTML =
      "<button onclick='this.innerText=\"Clicked\"'>Click Me</button>";
  const std::string iframeURL = [self URLForHTML:buttonHTML].spec();
  const std::string iframeHTML =
      base::StringPrintf("<iframe src='%s'></iframe>", iframeURL.c_str());

  [ChromeEarlGrey loadURL:[self URLForHTML:iframeHTML]];
  [ChromeEarlGrey waitForWebStateFrameContainingText:"Click Me"];

  NSData* apc_data = [self fetchLatestAPC];
  optimization_guide::proto::PageContext page_context;
  GREYAssertTrue(
      page_context.ParseFromArray([apc_data bytes], [apc_data length]),
      @"Failed to parse PageContext");

  FindNodeResult result = FindNodeWithText(
      page_context.annotated_page_content().root_node(), "Click Me", "");
  GREYAssertTrue(result.node != nullptr, @"Failed to find button node");
  std::string frameToken = result.frame_token;
  int nodeId = result.node->content_attributes().common_ancestor_dom_node_id();

  GREYAssertFalse(frameToken.empty(), @"Failed to get frame token.");
  GREYAssertTrue(nodeId > 0, @"Failed to get node ID.");

  optimization_guide::proto::Action action;
  optimization_guide::proto::ClickAction* clickAction = action.mutable_click();
  clickAction->set_tab_id([ChromeEarlGrey currentTabID].intValue);
  clickAction->set_click_type(optimization_guide::proto::ClickAction::LEFT);
  clickAction->set_click_count(optimization_guide::proto::ClickAction::SINGLE);

  optimization_guide::proto::ActionTarget* target =
      clickAction->mutable_target();
  target->set_content_node_id(nodeId);
  target->mutable_document_identifier()->set_serialized_token(frameToken);

  GREYAssertNil([self executeAction:action], @"Action execution failed.");

  [ChromeEarlGrey waitForWebStateFrameContainingText:"Clicked"];
}

// Tests that the click tool successfully clicks an element inside a
// cross-origin iframe.
- (void)testClickTool_worksOnCrossOriginIframe {
  const std::string buttonHTML =
      "<button onclick='this.innerText=\"Clicked\"'>Click Me</button>";
  const std::string iframeURL =
      [self URLForHTML:buttonHTML server:self.crossOriginServer].spec();
  const std::string iframeHTML =
      base::StringPrintf("<iframe src='%s'></iframe>", iframeURL.c_str());

  [ChromeEarlGrey loadURL:[self URLForHTML:iframeHTML]];
  [ChromeEarlGrey waitForWebStateFrameContainingText:"Click Me"];

  NSData* apc_data = [self fetchLatestAPC];
  optimization_guide::proto::PageContext page_context;
  GREYAssertTrue(
      page_context.ParseFromArray([apc_data bytes], [apc_data length]),
      @"Failed to parse PageContext");

  std::string frame_token = page_context.annotated_page_content()
                                .main_frame_data()
                                .document_identifier()
                                .serialized_token();
  FindNodeResult result =
      FindNodeWithText(page_context.annotated_page_content().root_node(),
                       "Click Me", frame_token);
  GREYAssertTrue(result.node != nullptr, @"Failed to find button node");

  std::string frameToken = result.frame_token;
  int nodeId = result.node->content_attributes().common_ancestor_dom_node_id();

  optimization_guide::proto::Action action;
  optimization_guide::proto::ClickAction* clickAction = action.mutable_click();
  clickAction->set_tab_id([ChromeEarlGrey currentTabID].intValue);
  clickAction->set_click_type(optimization_guide::proto::ClickAction::LEFT);
  clickAction->set_click_count(optimization_guide::proto::ClickAction::SINGLE);

  optimization_guide::proto::ActionTarget* target =
      clickAction->mutable_target();
  target->set_content_node_id(nodeId);
  target->mutable_document_identifier()->set_serialized_token(frameToken);

  GREYAssertNil([self executeAction:action], @"Action execution failed.");

  [ChromeEarlGrey waitForWebStateFrameContainingText:"Clicked"];
}

// Tests that a Click action that triggers navigation can be followed by a Wait
// action in a single task without causing a double-teardown crash.
// This is a regression test for crbug.com/532117001.
- (void)testClickTool_navigationFollowedByWait_doesNotCrash {
  GURL destinationURL = [self URLForHTML:"Hello"];
  std::string linkHTML = base::StringPrintf(
      "<a id='link' href='%s'>Go to B</a>", destinationURL.spec().c_str());
  [ChromeEarlGrey loadURL:[self URLForHTML:linkHTML]];
  [ChromeEarlGrey waitForWebStateContainingText:"Go to B"];

  // Create the Click and Wait actions.
  base::Value linkCoordinates = [ChromeEarlGrey
      evaluateJavaScript:[self findCenterJsForElementWithSelector:"#link"]];
  GREYAssertTrue(linkCoordinates.is_dict(), @"Link coordinates is not a dict");
  int x = static_cast<int>(linkCoordinates.GetDict().FindDouble("x").value());
  int y = static_cast<int>(linkCoordinates.GetDict().FindDouble("y").value());

  optimization_guide::proto::Actions actions;

  optimization_guide::proto::Action* clickLinkAction = actions.add_actions();
  optimization_guide::proto::ClickAction* clickLink =
      clickLinkAction->mutable_click();
  clickLink->set_tab_id([ChromeEarlGrey currentTabID].intValue);
  clickLink->set_click_type(optimization_guide::proto::ClickAction::LEFT);
  clickLink->set_click_count(optimization_guide::proto::ClickAction::SINGLE);
  clickLink->mutable_target()->mutable_coordinate()->set_x(x);
  clickLink->mutable_target()->mutable_coordinate()->set_y(y);

  optimization_guide::proto::Action* waitAction = actions.add_actions();
  waitAction->mutable_wait()->set_wait_time_ms(500);

  // Execute both actions in a single task. Under the hood, the same
  // ToolController runs both tools. This verifies that the lifetimes are
  // managed correctly and don't cause a crash.
  [self executeActions:actions];
}

// Tests that clicking an HTTP `<a target="_blank">` link via `ClickTool`
// navigates the controlled tab in-place instead of opening a second tab or
// presenting a blocked-popup infobar banner.
- (void)testClickTool_redirectsTargetBlankHTTPLinkToSameTab {
  const GURL destinationURL = self.testServer->GetURL("/destination.html");
  const std::string linkHTML =
      base::StringPrintf("<a id='deal' href='%s' target='_blank'>View Deal</a>",
                         destinationURL.spec().c_str());
  [ChromeEarlGrey loadURL:[self URLForHTML:linkHTML]];
  [ChromeEarlGrey waitForWebStateContainingText:"View Deal"];

  GREYAssertNil([self executeAction:[self clickActionForSelector:"#deal"]],
                @"Action execution failed.");

  [ChromeEarlGrey waitForWebStateContainingText:"You've arrived"];
  [ChromeEarlGrey waitForMainTabCount:1];
  GREYAssertEqual(destinationURL, [ChromeEarlGrey webStateLastCommittedURL],
                  @"Expected target=_blank link to navigate in the same tab.");
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kInfobarBannerViewIdentifier)]
      assertWithMatcher:grey_nil()];
}

// Tests that clicking an `about:blank` `<a target="_blank">` link on
// `/window_open.html` via `ClickTool` suppresses the popup without overwriting
// the opener document, opening a second tab, or showing a blocked-popup
// infobar banner.
- (void)testClickTool_suppressesTargetBlankAboutBlankLink {
  const GURL windowOpenURL = self.testServer->GetURL("/window_open.html");
  [ChromeEarlGrey loadURL:windowOpenURL];
  [ChromeEarlGrey waitForWebStateContainingText:"Expected result"];

  GREYAssertNil(
      [self executeAction:[self clickActionForSelector:
                                    "#webScenarioWindowOpenRegularLink"]],
      @"Action execution failed.");

  [ChromeEarlGrey waitForMainTabCount:1];
  GREYAssertEqual(windowOpenURL, [ChromeEarlGrey webStateLastCommittedURL],
                  @"Expected opener URL to remain unchanged.");
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kInfobarBannerViewIdentifier)]
      assertWithMatcher:grey_nil()];
}

#pragma mark - TypeTool Tests

// Tests that the TypeTool can successfully type in an <input> given its
// coordinates.
- (void)testTypeTool_typesByCoordinates {
  const std::string inputHTML = "<input type='text'>";
  [ChromeEarlGrey loadURL:[self URLForHTML:inputHTML]];
  [ChromeEarlGrey
      waitForWebStateContainingElement:[ElementSelector
                                           selectorWithCSSSelector:"input"]];

  optimization_guide::proto::Action action;
  optimization_guide::proto::TypeAction* typeAction = action.mutable_type();
  typeAction->set_tab_id([ChromeEarlGrey currentTabID].intValue);
  typeAction->set_text("Hello World");
  typeAction->set_mode(optimization_guide::proto::TypeAction::APPEND);

  [self setCoordinatesOnTarget:typeAction->mutable_target()
                  withSelector:"input"];

  GREYAssertNil([self executeAction:action], @"Action execution failed.");

  base::Value value = [ChromeEarlGrey
      evaluateJavaScript:@"document.querySelector('input').value"];
  GREYAssertEqualObjects(base::SysUTF8ToNSString(value.GetString()),
                         @"Hello World", @"Input value did not match");
}

// Tests that the TypeTool can successfully type in an <input> given its
// document and node identifiers.
- (void)testTypeTool_typesByIdentifiers {
  const std::string initialValue = "Initial";
  const std::string inputHTML = base::StringPrintf(
      "<input type='text' value='%s'>", initialValue.c_str());
  const std::string iframeURL = [self URLForHTML:inputHTML].spec();
  const std::string iframeHTML =
      base::StringPrintf("<iframe src='%s'></iframe>", iframeURL.c_str());

  [ChromeEarlGrey loadURL:[self URLForHTML:iframeHTML]];
  [ChromeEarlGrey
      waitForWebStateContainingElement:[ElementSelector
                                           selectorWithCSSSelector:"iframe"]];

  NSData* apcData = [self fetchLatestAPC];
  optimization_guide::proto::PageContext pageContext;
  GREYAssertTrue(pageContext.ParseFromArray([apcData bytes], [apcData length]),
                 @"Failed to parse PageContext");

  std::string mainFrameToken = pageContext.annotated_page_content()
                                   .main_frame_data()
                                   .document_identifier()
                                   .serialized_token();
  FindNodeResult result =
      FindNodeWithText(pageContext.annotated_page_content().root_node(),
                       initialValue, mainFrameToken);

  GREYAssertTrue(result.node != nullptr, @"Failed to find input node");
  int nodeId = result.node->content_attributes().common_ancestor_dom_node_id();

  optimization_guide::proto::Action action;
  optimization_guide::proto::TypeAction* typeAction = action.mutable_type();
  typeAction->set_tab_id([ChromeEarlGrey currentTabID].intValue);
  typeAction->set_text("Hello World");
  typeAction->set_mode(optimization_guide::proto::TypeAction::DELETE_EXISTING);

  optimization_guide::proto::ActionTarget* target =
      typeAction->mutable_target();
  target->set_content_node_id(nodeId);
  target->mutable_document_identifier()->set_serialized_token(
      result.frame_token);

  GREYAssertNil([self executeAction:action], @"Action execution failed.");

  base::Value value = [ChromeEarlGrey
      evaluateJavaScript:
          @"window.frames[0].document.querySelector('input').value"];
  GREYAssertEqualObjects(base::SysUTF8ToNSString(value.GetString()),
                         @"Hello World", @"Input value did not match");
}

// Tests that the `TypeTool` with `follow_by_enter = true` submits the enclosing
// form.
- (void)testTypeTool_followByEnterSubmitsForm {
  const std::string formHTML = R"(
    <form onsubmit="event.preventDefault(); window.formSubmitted = true;">
      <input type="text">
    </form>
  )";
  [ChromeEarlGrey loadURL:[self URLForHTML:formHTML]];
  [ChromeEarlGrey
      waitForWebStateContainingElement:[ElementSelector
                                           selectorWithCSSSelector:"input"]];

  optimization_guide::proto::Action action;
  optimization_guide::proto::TypeAction* typeAction = action.mutable_type();
  typeAction->set_tab_id([ChromeEarlGrey currentTabID].intValue);
  typeAction->set_text("Hello World");
  typeAction->set_mode(optimization_guide::proto::TypeAction::APPEND);
  typeAction->set_follow_by_enter(true);

  [self setCoordinatesOnTarget:typeAction->mutable_target()
                  withSelector:"input"];

  GREYAssertNil([self executeAction:action], @"Action execution failed.");

  base::Value value = [ChromeEarlGrey
      evaluateJavaScript:@"document.querySelector('input').value"];
  GREYAssertEqualObjects(base::SysUTF8ToNSString(value.GetString()),
                         @"Hello World", @"Input value did not match");

  [ChromeEarlGrey waitForJavaScriptCondition:@"window.formSubmitted === true"];
}

// Tests that `TypeTool` keeps the software keyboard hidden during and after
// typing into an `<input>`, and shows it again when the user taps the input.
- (void)testTypeTool_doesNotShowKeyboardDuringOrAfterActuation {
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/multi_field_form.html")];
  [ChromeEarlGrey
      waitForWebStateContainingElement:[ElementSelector
                                           selectorWithElementID:"username"]];

  optimization_guide::proto::Action action;
  optimization_guide::proto::TypeAction* typeAction = action.mutable_type();
  typeAction->set_tab_id([ChromeEarlGrey currentTabID].intValue);
  typeAction->set_text("Hello World");
  typeAction->set_mode(optimization_guide::proto::TypeAction::APPEND);
  [self setCoordinatesOnTarget:typeAction->mutable_target()
                  withSelector:"#username"];

  GREYAssertNil([self executeAction:action], @"Action execution failed.");

  base::Value value = [ChromeEarlGrey
      evaluateJavaScript:@"document.getElementById('username').value"];
  GREYAssertTrue(value.is_string(), @"Expected string input value.");
  GREYAssertEqualObjects(base::SysUTF8ToNSString(value.GetString()),
                         @"Hello World", @"Input value did not match");
  GREYAssertFalse([EarlGrey isKeyboardShownWithError:nil],
                  @"Keyboard should remain hidden while actuating.");

  // End actuation and verify the keyboard stays hidden, then appears when the
  // user taps the input.
  [ActorAppInterface stopAllTasks];
  AssertKeyboardStaysHidden();

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId("username")];
  [ChromeEarlGrey waitForKeyboardToAppear];
}

#pragma mark - ScrollTool Tests

// Tests that the ScrollTool can successfully scroll an element given its
// coordinates.
- (void)testScrollTool_scrollsByCoordinates {
  const std::string scrollableHTML =
      R"(
      <div id="outer" style='width: 100px; height: 100px; overflow: auto;'>
        <div id="inner" style='width: 200px; height: 200px;'></div>
      </div>
      )";
  [ChromeEarlGrey loadURL:[self URLForHTML:scrollableHTML]];
  [ChromeEarlGrey
      waitForWebStateContainingElement:[ElementSelector
                                           selectorWithCSSSelector:"div"]];

  optimization_guide::proto::Action action;
  optimization_guide::proto::ScrollAction* scrollAction =
      action.mutable_scroll();
  scrollAction->set_tab_id([ChromeEarlGrey currentTabID].intValue);
  scrollAction->set_direction(optimization_guide::proto::ScrollAction::DOWN);
  scrollAction->set_distance(12.999);

  [self setCoordinatesOnTarget:scrollAction->mutable_target()
                  withSelector:"#outer"];

  GREYAssertNil([self executeAction:action], @"Action execution failed.");

  // Safari's WkWebView rounds down the arguments provided to scrollTop and
  // scrollLeft.
  base::Value scrollTop = [ChromeEarlGrey
      evaluateJavaScript:
          @"Math.floor(document.querySelector('#outer').scrollTop).toString()"];
  GREYAssertEqualObjects(base::SysUTF8ToNSString(scrollTop.GetString()), @"12",
                         @"Element was not scrolled the expected distance.");
}

// Tests that the ScrollTool can successfully scroll an element given its
// document and node identifiers.
- (void)testScrollTool_scrollsByIdentifiers {
  const std::string scrollableHTML =
      R"(
      <div id='scroll' style='width: 100px; height: 100px; overflow: auto;'>
        Target
        <div style='width: 200px; height: 200px;'></div>
      </div>
      )";
  [ChromeEarlGrey loadURL:[self URLForHTML:scrollableHTML]];
  [ChromeEarlGrey waitForWebStateContainingText:"Target"];

  NSData* apcData = [self fetchLatestAPC];
  optimization_guide::proto::PageContext pageContext;
  GREYAssertTrue(pageContext.ParseFromArray([apcData bytes], [apcData length]),
                 @"Failed to parse PageContext");

  std::string mainFrameToken = pageContext.annotated_page_content()
                                   .main_frame_data()
                                   .document_identifier()
                                   .serialized_token();
  FindNodeResult result =
      FindNodeWithText(pageContext.annotated_page_content().root_node(),
                       "Target", mainFrameToken);
  GREYAssertTrue(result.node != nullptr,
                 @"Failed to find text node with \"Target\"");
  GREYAssertTrue(result.node->content_attributes().has_text_data(),
                 @"Text node does not have text data");

  // Scroll the parent node since "Target" is in a TEXT node and only ELEMENT
  // nodes are scrollable.
  int nodeId =
      result.parent->content_attributes().common_ancestor_dom_node_id();
  optimization_guide::proto::Action action;
  optimization_guide::proto::ScrollAction* scrollAction =
      action.mutable_scroll();
  scrollAction->set_tab_id([ChromeEarlGrey currentTabID].intValue);
  scrollAction->set_direction(optimization_guide::proto::ScrollAction::DOWN);
  scrollAction->set_distance(12.999);

  optimization_guide::proto::ActionTarget* target =
      scrollAction->mutable_target();
  target->set_content_node_id(nodeId);
  target->mutable_document_identifier()->set_serialized_token(
      result.frame_token);

  GREYAssertNil([self executeAction:action], @"Action execution failed.");

  // Safari's WkWebView rounds down the arguments provided to scrollTop and
  // scrollLeft.
  base::Value scrollTop =
      [ChromeEarlGrey evaluateJavaScript:@"Math.floor(document.getElementById('"
                                         @"scroll').scrollTop).toString()"];
  GREYAssertEqualObjects(base::SysUTF8ToNSString(scrollTop.GetString()), @"12",
                         @"Element was not scrolled the expected distance.");
}

// Tests that the ScrollTool can successfully scroll the viewport when target is
// omitted.
- (void)testScrollTool_scrollsViewport {
  const std::string scrollableHTML = R"(
      <div id='big-div' style='height: 2000px;'>
      </div>
  )";
  [ChromeEarlGrey loadURL:[self URLForHTML:scrollableHTML]];
  [ChromeEarlGrey
      waitForWebStateContainingElement:[ElementSelector
                                           selectorWithCSSSelector:"#big-div"]];

  NSData* apcData = [self fetchLatestAPC];
  optimization_guide::proto::PageContext pageContext;
  GREYAssertTrue(pageContext.ParseFromArray([apcData bytes], [apcData length]),
                 @"Failed to parse PageContext");

  optimization_guide::proto::Action action;
  optimization_guide::proto::ScrollAction* scrollAction =
      action.mutable_scroll();
  scrollAction->set_tab_id([ChromeEarlGrey currentTabID].intValue);
  scrollAction->set_direction(optimization_guide::proto::ScrollAction::DOWN);
  scrollAction->set_distance(123);

  GREYAssertNil([self executeAction:action], @"Action execution failed.");

  base::Value scrollTop = [ChromeEarlGrey
      evaluateJavaScript:@"document.scrollingElement.scrollTop.toString()"];
  GREYAssertEqualObjects(base::SysUTF8ToNSString(scrollTop.GetString()), @"123",
                         @"Viewport was not scrolled");
}

#pragma mark - ScrollToTool Tests

// Tests that the ScrollToTool can successfully scroll an element into view
// when given its coordinates.
- (void)testScrollToTool_scrollsByCoordinates {
  // Make the target div nearly hidden, with only its top-left corner in view.
  const std::string scrollableHTML =
      R"(
      <style>body { margin: 0; }</style>
      <div id="outer" style="width: 200px; height: 200px; overflow: auto;">
        <div id="target" style="position: relative; left: 190px; top: 190px;
                                width: 50px; height: 50px; background: red;">
        </div>
        <div id="spacer" style="height: 500px;width: 500px"></div>
      </div>
      )";
  [ChromeEarlGrey loadURL:[self URLForHTML:scrollableHTML]];
  [ChromeEarlGrey
      waitForWebStateContainingElement:[ElementSelector
                                           selectorWithCSSSelector:"#target"]];
  NSString* getCoordinates = base::SysUTF8ToNSString(R"(
        (function() {
          const rect = document.querySelector('#target')
                               .getBoundingClientRect();
          return {x: rect.left, y: rect.top};
        })();
      )");
  base::Value coordinates = [ChromeEarlGrey evaluateJavaScript:getCoordinates];
  GREYAssertTrue(coordinates.is_dict(), @"Result is not a dict");

  optimization_guide::proto::Action action;
  optimization_guide::proto::ScrollToAction* scrollToAction =
      action.mutable_scroll_to();
  scrollToAction->set_tab_id([ChromeEarlGrey currentTabID].intValue);
  optimization_guide::proto::ActionTarget* target =
      scrollToAction->mutable_target();
  target->mutable_coordinate()->set_x(
      static_cast<int>(coordinates.GetDict().FindDouble("x").value()));
  target->mutable_coordinate()->set_y(
      static_cast<int>(coordinates.GetDict().FindDouble("y").value()));

  GREYAssertNil([self executeAction:action], @"Action execution failed.");

  // Verify that the target is now fully within view of the outer container.
  std::string checkScroll = R"(
    (function() {
      const outer = document.getElementById('outer').getBoundingClientRect();
      const target = document.getElementById('target').getBoundingClientRect();
      const visibleX = target.left >= outer.left && target.right <= outer.right;
      const visibleY = target.top >= outer.top && target.bottom <= outer.bottom;
      return visibleX && visibleY;
    })()
    )";
  base::Value scrolled =
      [ChromeEarlGrey evaluateJavaScript:base::SysUTF8ToNSString(checkScroll)];
  GREYAssertTrue(
      scrolled.GetBool(),
      @"The target element is not fully within view of its container.");
}

// Tests that the ScrollToTool can successfully scroll an element into view
// given its document and node identifiers.
- (void)testScrollToTool_scrollsByIdentifiers {
  const std::string scrollableHTML =
      R"(
      <style>body { margin: 0; }</style>
      <div id="outer" style="width: 200px; height: 200px; overflow: auto;">
        <button id="target" style="position:relative; left:300px; width: 50px;
                                  height: 50px;">Target</button>
        <div id="spacer" style="height: 500px;width: 500px"></div>
      </div>
      )";
  [ChromeEarlGrey loadURL:[self URLForHTML:scrollableHTML]];
  [ChromeEarlGrey waitForWebStateContainingText:"Target"];

  NSData* apcData = [self fetchLatestAPC];
  optimization_guide::proto::PageContext pageContext;
  GREYAssertTrue(pageContext.ParseFromArray([apcData bytes], [apcData length]),
                 @"Failed to parse PageContext");
  std::string mainFrameToken = pageContext.annotated_page_content()
                                   .main_frame_data()
                                   .document_identifier()
                                   .serialized_token();
  FindNodeResult result =
      FindNodeWithText(pageContext.annotated_page_content().root_node(),
                       "Target", mainFrameToken);
  GREYAssertTrue(result.node != nullptr,
                 @"Failed to find text node with \"Target\"");
  GREYAssertTrue(result.parent != nullptr, @"Failed to find parent node");

  int nodeId =
      result.parent->content_attributes().common_ancestor_dom_node_id();
  optimization_guide::proto::Action action;
  optimization_guide::proto::ScrollToAction* scrollToAction =
      action.mutable_scroll_to();
  scrollToAction->set_tab_id([ChromeEarlGrey currentTabID].intValue);
  optimization_guide::proto::ActionTarget* target =
      scrollToAction->mutable_target();
  target->set_content_node_id(nodeId);
  target->mutable_document_identifier()->set_serialized_token(
      result.frame_token);

  GREYAssertNil([self executeAction:action], @"Action execution failed.");

  // Verify that the target is now fully within view of the outer container.
  std::string checkScroll = R"(
    (function() {
      const outer = document.getElementById('outer').getBoundingClientRect();
      const target = document.getElementById('target').getBoundingClientRect();
      const visibleX = target.left >= outer.left && target.right <= outer.right;
      const visibleY = target.top >= outer.top && target.bottom <= outer.bottom;
      return visibleX && visibleY;
    })()
    )";
  base::Value scrolled =
      [ChromeEarlGrey evaluateJavaScript:base::SysUTF8ToNSString(checkScroll)];
  GREYAssertTrue(scrolled.GetBool(),
                 @"The target element is not within view of its container.");
}

#pragma mark - SelectTool Tests

// Tests that the SelectTool can successfully select an option in a <select>
// given its coordinates.
- (void)testSelectTool_selectsByCoordinates {
  const std::string selectHTML =
      R"(
      <select>
        <option value='v1'>Option 1</option>
        <option value='v2'>Option 2</option>
      </select>
      )";
  [ChromeEarlGrey loadURL:[self URLForHTML:selectHTML]];
  [ChromeEarlGrey
      waitForWebStateContainingElement:[ElementSelector
                                           selectorWithCSSSelector:"select"]];

  optimization_guide::proto::Action action;
  optimization_guide::proto::SelectAction* selectAction =
      action.mutable_select();
  selectAction->set_tab_id([ChromeEarlGrey currentTabID].intValue);
  selectAction->set_value("v2");

  [self setCoordinatesOnTarget:selectAction->mutable_target()
                  withSelector:"select"];

  GREYAssertNil([self executeAction:action], @"Action execution failed.");

  bool success = base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        base::Value value = [ChromeEarlGrey
            evaluateJavaScript:@"document.querySelector('select').value"];
        return value.is_string() && value.GetString() == "v2";
      });
  GREYAssertTrue(success, @"Select value did not match");
}

// Tests that the SelectTool can successfully select an option in a <select>
// given its document and node identifiers.
- (void)testSelectTool_selectsByIdentifiers {
  const std::string selectHTML =
      R"(
      <select>
        <option value='v1'>Option 1</option>
        <option value='v2'>Option 2</option>
      </select>
      )";
  [ChromeEarlGrey loadURL:[self URLForHTML:selectHTML]];
  [ChromeEarlGrey
      waitForWebStateContainingElement:[ElementSelector
                                           selectorWithCSSSelector:"select"]];

  NSData* apcData = [self fetchLatestAPC];
  optimization_guide::proto::PageContext pageContext;
  GREYAssertTrue(pageContext.ParseFromArray([apcData bytes], [apcData length]),
                 @"Failed to parse PageContext");

  std::string mainFrameToken = pageContext.annotated_page_content()
                                   .main_frame_data()
                                   .document_identifier()
                                   .serialized_token();
  FindNodeResult result = FindNodeWithPredicate(
      pageContext.annotated_page_content().root_node(),
      [](const optimization_guide::proto::ContentNode& n) {
        return n.content_attributes().has_form_control_data() &&
               n.content_attributes().form_control_data().form_control_type() ==
                   optimization_guide::proto::FormControlType::
                       FORM_CONTROL_TYPE_SELECT_ONE;
      },
      mainFrameToken);

  GREYAssertTrue(result.node != nullptr, @"Failed to find select node");
  int nodeId = result.node->content_attributes().common_ancestor_dom_node_id();

  optimization_guide::proto::Action action;
  optimization_guide::proto::SelectAction* selectAction =
      action.mutable_select();
  selectAction->set_tab_id([ChromeEarlGrey currentTabID].intValue);
  selectAction->set_value("v2");
  selectAction->mutable_target()->set_content_node_id(nodeId);
  selectAction->mutable_target()
      ->mutable_document_identifier()
      ->set_serialized_token(result.frame_token);

  GREYAssertNil([self executeAction:action], @"Action execution failed.");

  bool success = base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        base::Value value = [ChromeEarlGrey
            evaluateJavaScript:@"document.querySelector('select').value"];
        return value.is_string() && value.GetString() == "v2";
      });
  GREYAssertTrue(success, @"Select value did not match");
}

#pragma mark - DragAndReleaseTool Tests

// Tests that the DragAndReleaseTool can successfully drag and drop an element
// given coordinates.
- (void)testDragAndReleaseTool_dragsByCoordinates {
  const std::string dragHTML =
      R"(
      <div id='source' draggable='true'
           style='width: 80px; height: 80px; background: red;'>Source</div>
      <div id='target'
           style='width: 80px; height: 80px; background: blue;
                  margin-top: 50px;'
           ondragover='event.preventDefault();'
           ondrop='this.innerText="Dropped";'>Target</div>
      )";
  [ChromeEarlGrey loadURL:[self URLForHTML:dragHTML]];
  [ChromeEarlGrey
      waitForWebStateContainingElement:[ElementSelector
                                           selectorWithCSSSelector:"#source"]];
  [ChromeEarlGrey
      waitForWebStateContainingElement:[ElementSelector
                                           selectorWithCSSSelector:"#target"]];

  optimization_guide::proto::Action action;
  optimization_guide::proto::DragAndReleaseAction* dragAction =
      action.mutable_drag_and_release();
  dragAction->set_tab_id([ChromeEarlGrey currentTabID].intValue);

  [self setCoordinatesOnTarget:dragAction->mutable_from_target()
                  withSelector:"#source"];
  [self setCoordinatesOnTarget:dragAction->mutable_to_target()
                  withSelector:"#target"];

  GREYAssertNil([self executeAction:action], @"Action execution failed.");

  [ChromeEarlGrey waitForWebStateContainingText:"Dropped"];
}

// Tests that the DragAndReleaseTool can successfully drag an element
// given its document and node identifiers for the source target.
- (void)testDragAndReleaseTool_dragsByIdentifiers {
  const std::string dragHTML =
      R"(
      <input type='range' id='slider' min='0' max='100' value='0'
             style='width: 200px;'>
      )";
  [ChromeEarlGrey loadURL:[self URLForHTML:dragHTML]];
  [ChromeEarlGrey
      waitForWebStateContainingElement:[ElementSelector
                                           selectorWithCSSSelector:"#slider"]];

  NSData* apcData = [self fetchLatestAPC];
  optimization_guide::proto::PageContext pageContext;
  GREYAssertTrue(pageContext.ParseFromArray([apcData bytes], [apcData length]),
                 @"Failed to parse PageContext");

  std::string mainFrameToken = pageContext.annotated_page_content()
                                   .main_frame_data()
                                   .document_identifier()
                                   .serialized_token();
  FindNodeResult result = FindNodeWithPredicate(
      pageContext.annotated_page_content().root_node(),
      [](const optimization_guide::proto::ContentNode& n) {
        return n.content_attributes().has_form_control_data() &&
               n.content_attributes().form_control_data().form_control_type() ==
                   optimization_guide::proto::FormControlType::
                       FORM_CONTROL_TYPE_INPUT_RANGE;
      },
      mainFrameToken);

  GREYAssertTrue(result.node != nullptr, @"Failed to find slider node");
  int nodeId = result.node->content_attributes().common_ancestor_dom_node_id();

  optimization_guide::proto::Action action;
  optimization_guide::proto::DragAndReleaseAction* dragAction =
      action.mutable_drag_and_release();
  dragAction->set_tab_id([ChromeEarlGrey currentTabID].intValue);

  dragAction->mutable_from_target()->set_content_node_id(nodeId);
  dragAction->mutable_from_target()
      ->mutable_document_identifier()
      ->set_serialized_token(result.frame_token);

  base::Value rect = [ChromeEarlGrey
      evaluateJavaScript:
          @"const r = "
          @"document.querySelector('#slider').getBoundingClientRect(); "
          @"[r.left + r.width, r.top + r.height / 2]"];
  GREYAssertTrue(rect.is_list() && rect.GetList().size() == 2,
                 @"Failed to get rect");
  dragAction->mutable_to_target()->mutable_coordinate()->set_x(
      static_cast<int>(rect.GetList()[0].GetDouble()));
  dragAction->mutable_to_target()->mutable_coordinate()->set_y(
      static_cast<int>(rect.GetList()[1].GetDouble()));

  GREYAssertNil([self executeAction:action], @"Action execution failed.");

  bool success = base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        base::Value value = [ChromeEarlGrey
            evaluateJavaScript:@"document.querySelector('#slider').value"];
        return value.is_string() && value.GetString() == "100";
      });
  GREYAssertTrue(success, @"Slider value did not reach 100 after drag");
}

#pragma mark - Tab Observation Tests

// Observes the current tab once like an actor task does. Returns the decoded
// screenshot, or nil and sets `error` if the observation failed.
- (NSData*)observeCurrentTabScreenshotWithError:(NSError**)error {
  __block NSData* screenshot = nil;
  __block NSError* observationError = nil;
  __block BOOL completed = NO;
  [ActorAppInterface observeCurrentTabScreenshotWithCompletion:^(
                         NSData* data, NSError* blockError) {
    screenshot = data;
    observationError = blockError;
    completed = YES;
  }];
  // `kWaitForActionTimeout` exceeds the app-side observation timeout
  // (`kActorTabObservationPageContextTimeout`), so the app reports its own
  // result first and no observation is left in flight.
  GREYAssertTrue(
      [[GREYCondition conditionWithName:@"Wait for tab observation"
                                  block:^BOOL {
                                    return completed;
                                  }]
          waitWithTimeout:base::test::ios::kWaitForActionTimeout.InSecondsF()],
      @"Tab observation timed out.");
  if (error) {
    *error = observationError;
  }
  return screenshot;
}

// Tests that a tab observation screenshot is encoded as JPEG, like desktop.
- (void)testObserveTab_screenshotIsJPEG {
  [ChromeEarlGrey loadURL:[self URLForHTML:"<p>Observed page</p>"]];
  [ChromeEarlGrey waitForWebStateContainingText:"Observed page"];

  // The first observation after a cold app launch can fail on loaded
  // simulators while WebKit warms up, e.g. when page context extraction
  // exceeds the production observation timeout. This test checks the
  // screenshot encoding, not extraction latency, so it retries.
  NSData* screenshot = nil;
  NSError* error = nil;
  for (int attempt = 0; attempt < kMaxTabObservationAttempts && !screenshot;
       ++attempt) {
    screenshot = [self observeCurrentTabScreenshotWithError:&error];
  }
  GREYAssertNotNil(screenshot, @"Failed to observe the tab screenshot: %@",
                   error);
  NSData* JPEGMagic = [NSData dataWithBytes:"\xFF\xD8\xFF" length:3];
  GREYAssertTrue(
      screenshot.length > JPEGMagic.length &&
          [[screenshot subdataWithRange:NSMakeRange(0, JPEGMagic.length)]
              isEqualToData:JPEGMagic],
      @"Expected a JPEG tab observation screenshot.");
}

// Tests that `fetchLatestAPC` (using the tab observation config) grafts a
// cross-site iframe with its content under the iframe node, lists the iframe in
// `ScreenshotInfo.iframe_info` with its committed origin and node box for
// server-side screenshot blackout, and populates `coarse_autofill_field_type`
// on recognized address form fields.
- (void)testFetchLatestAPC_graftsCrossSiteIframeAndExtractsAutofill {
  const std::string iframeText = "Cross-site iframe text";
  GURL crossSiteIframeURL =
      [self URLForHTML:base::StringPrintf("<p>%s</p>", iframeText.c_str())
                server:self.crossOriginServer];
  // The test servers run on 127.0.0.1, and different ports are still
  // same-site, so use a different host to make the iframe cross-site.
  GURL::Replacements hostReplacements;
  hostReplacements.SetHostStr("localhost");
  crossSiteIframeURL = crossSiteIframeURL.ReplaceComponents(hostReplacements);

  const std::string mainHTML = base::StringPrintf(
      R"(
      <form name='address_form' id='address_form'>
        Name: <input type='text' name='name' id='name' autocomplete='name'><br/>
        Address: <input type='text' name='address' id='address'
                        autocomplete='street-address'><br/>
        City: <input type='text' name='city' id='city'
                     autocomplete='address-level2'><br/>
        State: <input type='text' name='state' id='state'
                      autocomplete='address-level1'><br/>
        Zip: <input type='text' name='zip' id='zip'
                    autocomplete='postal-code'><br/>
      </form>
      <iframe id='cross_site_iframe' src='%s'></iframe>
      )",
      crossSiteIframeURL.spec().c_str());

  const GURL mainURL = [self URLForHTML:mainHTML];
  GREYAssertNotEqual(mainURL.host(), crossSiteIframeURL.host(),
                     @"Main frame and iframe must use distinct hosts.");

  [ChromeEarlGrey loadURL:mainURL];
  [ChromeEarlGrey waitForWebStateContainingText:"Address:"];
  [ChromeEarlGrey waitForWebStateFrameContainingText:iframeText];
  GREYAssertTrue([AutofillAppInterface waitForFormToBeCachedInMainFrame],
                 @"Address form was not cached by Autofill.");

  NSData* apcData = [self fetchLatestAPC];
  GREYAssertNotNil(apcData, @"Failed to fetch APC.");
  optimization_guide::proto::PageContext pageContext;
  GREYAssertTrue(pageContext.ParseFromArray([apcData bytes], [apcData length]),
                 @"Failed to parse PageContext.");

  const optimization_guide::proto::AnnotatedPageContent& apc =
      pageContext.annotated_page_content();
  const optimization_guide::proto::ContentNode& rootNode = apc.root_node();
  const std::string mainFrameToken =
      apc.main_frame_data().document_identifier().serialized_token();

  // The cross-site iframe is grafted: its node carries the child frame data,
  // with the committed origin and the child `document.URL`.
  FindNodeResult iframeResult = FindNodeWithPredicate(
      rootNode,
      [](const optimization_guide::proto::ContentNode& node) {
        return node.content_attributes().attribute_type() ==
               optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME;
      },
      mainFrameToken);
  GREYAssertTrue(iframeResult.node != nullptr,
                 @"Expected an iframe node in the APC tree.");
  const optimization_guide::proto::IframeData& iframeData =
      iframeResult.node->content_attributes().iframe_data();
  GREYAssertTrue(iframeData.has_frame_data(),
                 @"Expected `frame_data` on the cross-site iframe.");
  GREYAssertFalse(iframeData.has_redacted_frame_metadata(),
                  @"The cross-site iframe must not be redacted.");
  const optimization_guide::proto::FrameData& iframeFrameData =
      iframeData.frame_data();
  const std::string crossSiteOrigin =
      url::Origin::Create(crossSiteIframeURL).Serialize();
  GREYAssertEqual(iframeFrameData.security_origin().value(), crossSiteOrigin,
                  @"Expected the committed cross-site origin in the iframe "
                  @"`frame_data`.");
  GREYAssertEqual(iframeFrameData.url(), crossSiteIframeURL.spec(),
                  @"Expected the child document URL in the iframe "
                  @"`frame_data`.");
  const std::string iframeToken =
      iframeFrameData.document_identifier().serialized_token();
  GREYAssertFalse(iframeToken.empty(),
                  @"Expected a document token on the cross-site iframe.");

  // The iframe content is grafted under the iframe node, in the iframe
  // document. Searching from the root resets the frame token at each IFRAME
  // node, so the token proves which frame holds the text.
  FindNodeResult textResult =
      FindNodeWithText(rootNode, iframeText, mainFrameToken);
  GREYAssertTrue(textResult.node != nullptr,
                 @"Expected the cross-site iframe text in the APC tree.");
  GREYAssertEqual(textResult.frame_token, iframeToken,
                  @"Expected the iframe text in the iframe document.");

  // The iframe is listed for server-side screenshot blackout with its node box.
  // `PageContextWrapper` scales the box by the zoom scale to match the
  // screenshot, and this page has no viewport tag, so it may render below 1x.
  // `window.visualViewport.scale` gives that zoom scale: production reads
  // `scrollViewProxy.zoomScale`, and WKWebView reports that same scroll view
  // zoom scale as the main frame's page scale. They can differ only during a
  // zoom gesture or animation, and this test does not zoom. The tolerance
  // covers outward rounding (floor on min edges, ceil on max edges) to whole
  // points and the float precision of the scale.
  const optimization_guide::proto::BoundingRect& iframeBox =
      iframeResult.node->content_attributes().geometry().visible_bounding_box();
  GREYAssertTrue(iframeBox.width() > 0 && iframeBox.height() > 0,
                 @"Expected a non-empty visible box on the iframe node.");
  const optimization_guide::proto::ScreenshotInfo& screenshotInfo =
      apc.gemini_in_chrome_page_metadata().screenshot_info();
  GREYAssertEqual(screenshotInfo.iframe_info_size(), 1,
                  @"Expected exactly one `iframe_info` entry.");
  const optimization_guide::proto::IframeInfo& crossSiteIframeInfo =
      screenshotInfo.iframe_info(0);
  GREYAssertEqual(crossSiteIframeInfo.security_origin().value(),
                  crossSiteOrigin,
                  @"Expected the committed cross-site origin in "
                  @"`iframe_info`.");
  GREYAssertEqual(crossSiteIframeInfo.url(), crossSiteIframeURL.spec(),
                  @"Expected the child document URL in `iframe_info`.");
  const optimization_guide::proto::BoundingRect& infoBox =
      crossSiteIframeInfo.bounding_box();
  GREYAssertTrue(infoBox.width() > 0 && infoBox.height() > 0,
                 @"Expected a non-empty `iframe_info` box.");
  std::optional<double> zoomScale =
      [ChromeEarlGrey evaluateJavaScript:@"window.visualViewport.scale"]
          .GetIfDouble();
  GREYAssertTrue(zoomScale.has_value() && *zoomScale > 0,
                 @"Expected a positive `window.visualViewport.scale`.");
  constexpr double kBoxTolerance = 2;
  const std::pair<int, int> infoAndNodeValues[] = {
      {infoBox.x(), iframeBox.x()},
      {infoBox.y(), iframeBox.y()},
      {infoBox.width(), iframeBox.width()},
      {infoBox.height(), iframeBox.height()},
  };
  for (const std::pair<int, int>& values : infoAndNodeValues) {
    const int infoValue = values.first;
    const int nodeValue = values.second;
    GREYAssertTrue(
        std::abs(infoValue - nodeValue * *zoomScale) <= kBoxTolerance,
        @"Expected the `iframe_info` box to be the node box scaled by %f: "
        @"got %d for %d.",
        *zoomScale, infoValue, nodeValue);
  }

  // The address field carries its Autofill coarse type.
  FindNodeResult addressFieldResult = FindNodeWithPredicate(
      rootNode,
      [](const optimization_guide::proto::ContentNode& node) {
        return node.content_attributes().has_form_control_data() &&
               node.content_attributes().form_control_data().field_name() ==
                   "address";
      },
      mainFrameToken);
  GREYAssertTrue(addressFieldResult.node != nullptr,
                 @"Expected an address form control node.");
  const optimization_guide::proto::FormControlData& formControlData =
      addressFieldResult.node->content_attributes().form_control_data();
  GREYAssertEqual(formControlData.coarse_autofill_field_type_size(), 1,
                  @"Expected `coarse_autofill_field_type` to be set.");
  GREYAssertEqual(formControlData.coarse_autofill_field_type(0),
                  optimization_guide::proto::COARSE_AUTOFILL_FIELD_TYPE_ADDRESS,
                  @"Expected an address coarse type on the address field.");
}

@end
