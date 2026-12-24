// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "base/feature_list.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/actor/tools/type_tool_request.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/point_conversions.h"

using base::test::TestFuture;
using content::EvalJs;
using content::ExecJs;
using content::GetDOMNodeId;

namespace actor {

namespace {

// NOTE: A separate suite of UI interaction tests validates the
// end-to-end integration from the Glic client, through the action proto
// conversion, to the execution of this tool.
//
// For Glic integration coverage of these scenarios, see the interactive
// UI tests in the chrome/browser/glic/host/ directory.
class ActorTypeToolBrowserTest : public ActorToolsTest {
 public:
  ActorTypeToolBrowserTest() {
    feature_list_.InitAndEnableFeature(
        features::kGlicActorRejectInteractionDisallowedTargets);
  }
  ~ActorTypeToolBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class ActorTypeToolToctouBrowserTest : public ActorToolsTest {
 public:
  ActorTypeToolToctouBrowserTest() {
    feature_list_.InitAndEnableFeature(features::kGlicActorToctouValidation);
  }
  ~ActorTypeToolToctouBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Basic test of the TypeTool - ensure typed string containing composition
// characters is entered into an input box.
// Flaky timeouts on sanitizer builds and in certain debug builds:
// https://crbug.com/453258855
#if defined(ADDRESS_SANITIZER) || !defined(NDEBUG)
#define MAYBE_TypeTool_TextInputCompositionCharacters \
  DISABLED_TypeTool_TextInputCompositionCharacters
#else
#define MAYBE_TypeTool_TextInputCompositionCharacters \
  TypeTool_TextInputCompositionCharacters
#endif
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest,
                       MAYBE_TypeTool_TextInputCompositionCharacters) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  const std::string typed_string =
      "Acute: ÁÉÍÓÚÝáéíóúý. Grave: ÀÈÌÒÙàèìòù. Umlaut: ÄËÏÖÜŸäëïöüÿ. "
      "Tilde: ÃÑÕãñõ. Circumflex: ÂÊÎÔÛâêîôû. Cedilla: Çç.";
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                      /*follow_by_enter=*/true);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(typed_string,
            EvalJs(web_contents(), "document.getElementById('input').value"));
}

// Basic test of the TypeTool - ensure typed string containing composition
// characters is entered into an input box.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest,
                       TypeTool_TextInputAltGrCharacter) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  const std::string typed_string =
      "Symbols: ¡§©®¶. Currency: ¢£¥. Ordinals: ¹²³. "
      "Letters: ßæåøðþÆÅØÐÞ. Micro: µ.";
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                      /*follow_by_enter=*/true);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(typed_string,
            EvalJs(web_contents(), "document.getElementById('input').value"));
}

// Basic test of the TypeTool - ensure typed string is entered into an input
// box.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest, TypeTool_TextInput) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_TRUE(ExecJs(web_contents(),
                     "document.getElementById('input').ariaDisabled = true"));

  std::string typed_string = "test";
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                      /*follow_by_enter=*/true);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(typed_string,
            EvalJs(web_contents(), "document.getElementById('input').value"));
}

// Basic test of the TypeTool - ensure typed string is entered into an input
// box.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest,
                       TypeTool_TextInputAnyCharacter) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::string typed_string = "你好こんにちはпривет";
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                      /*follow_by_enter=*/true);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(typed_string,
            EvalJs(web_contents(), "document.getElementById('input').value"));
  EXPECT_EQ("input,keydown,click,keyup",
            EvalJs(web_contents(), "getStableEventLog()"));
}

// Ensure the PasteText fallback does not press Enter when follow_by_enter is
// false.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest,
                       TypeTool_TextInputAnyCharacterNoFollowByEnter) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::string typed_string = "你好🐈";
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                      /*follow_by_enter=*/false);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(typed_string,
            EvalJs(web_contents(), "document.getElementById('input').value"));
  EXPECT_EQ("input", EvalJs(web_contents(), "getStableEventLog()"));
}

// Tests that it is possible to type an empty string when the existing field
// is empty (effectively a no-op).
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest,
                       TypeTool_TextInputEmptyString) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::string empty_string;
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);
  ASSERT_EQ(empty_string,
            EvalJs(web_contents(), "document.getElementById('input').value"));
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), empty_string,
                      /*follow_by_enter=*/true);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(empty_string,
            EvalJs(web_contents(), "document.getElementById('input').value"));
}

// Ensure that if the page creates and focus on to a new input upon focusing on
// the original target (even if the original target is readonly), type tool will
// continue on to the new input.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest,
                       TypeTool_TextInputAtNewlyCreatedNode) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/type_dynamic_input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // #input3 is set up to be readonly with a click handler that will spawn a
  // clone of itself (#input3-clone) in its place without the readonly tag
  // that's focused and ready to accept input.
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);

  std::string typed_string = "abc";
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                      /*follow_by_enter=*/false);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  // The input should go to the cloned input while original input remains
  // readonly.
  EXPECT_EQ("",
            EvalJs(web_contents(), "document.getElementById('input').value"));
  EXPECT_EQ(
      typed_string,
      EvalJs(web_contents(), "document.getElementById('inputclone').value"));
}

// TypeTool fails when target is non-existent.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest, TypeTool_NonExistentNode) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::string typed_string = "test";
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), kNonExistentContentNodeId, typed_string,
                      /*follow_by_enter=*/true);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kInvalidDomNodeId);
  EXPECT_EQ("",
            EvalJs(web_contents(), "document.getElementById('input').value"));
}

// TypeTool fails when target is disabled.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest, TypeTool_DisabledInput) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_TRUE(ExecJs(web_contents(),
                     "document.getElementById('input').disabled = true"));

  std::string typed_string = "test";
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);

  {
    std::unique_ptr<ToolRequest> action =
        MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                        /*follow_by_enter=*/true);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectElementDisabledResultWithReason(result, "disabled");
    EXPECT_EQ("",
              EvalJs(web_contents(), "document.getElementById('input').value"));
  }

  // Reenable the input and set it to readOnly, the action should now pass but
  // the input value won't change.

  ASSERT_TRUE(ExecJs(web_contents(),
                     "document.getElementById('input').disabled = false"));
  ASSERT_TRUE(ExecJs(web_contents(),
                     "document.getElementById('input').readOnly = true"));

  {
    std::unique_ptr<ToolRequest> action =
        MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                        /*follow_by_enter=*/true);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    EXPECT_EQ("",
              EvalJs(web_contents(), "document.getElementById('input').value"));
  }
}

IN_PROC_BROWSER_TEST_F(ActorTypeToolToctouBrowserTest,
                       TypeTool_RequiresTargetInLastApc) {
  // Type rejects a target added after APC was saved.
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // Save APC before adding the input.
  GetPageApc();

  // Add a live input that is missing from the saved APC.
  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    const late_input = document.createElement('input');
    late_input.id = 'late-input';
    document.body.appendChild(late_input);
  )JS"));

  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#late-input");
  ASSERT_TRUE(input_id);

  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), "late text",
                      /*follow_by_enter=*/true);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  ExpectErrorResult(result, mojom::ActionResultCode::kInvalidDomNodeId);
  EXPECT_EQ("", EvalJs(web_contents(),
                       "document.getElementById('late-input').value"));
}

// Ensure type tool sends the expected events to an input box.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest, TypeTool_Events) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // The log starts empty.
  ASSERT_EQ("", EvalJs(web_contents(), "input_event_log.join(',')"));

  std::string typed_string = "ab";

  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                      /*follow_by_enter=*/true);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(
      // a
      "keydown,input,keyup,"
      // b
      "keydown,input,keyup,"
      // enter (causes submit to "click")
      "keydown,click,keyup",
      EvalJs(web_contents(), "getStableEventLog()"));
}

// Tests that it is possible to type an empty string (which has the effect of
// deleting any existing value) and the correct events are sent.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest, TypeTool_Events_EmptyString) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // The log starts empty.
  ASSERT_EQ("", EvalJs(web_contents(), "input_event_log.join(',')"));

  std::string empty_string;

  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);
  ASSERT_TRUE(
      ExecJs(web_contents(),
             "document.getElementById('input').value = \'pumpkin pie\'"));

  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), empty_string,
                      /*follow_by_enter=*/true);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(empty_string,
            EvalJs(web_contents(), "document.getElementById('input').value"));
  EXPECT_EQ(
      // backspace
      "keydown,input,keyup,"
      // enter (causes submit to "click")
      "keydown,click,keyup",
      EvalJs(web_contents(), "getStableEventLog()"));
}

// Ensure type tool sends the expected events to an input box.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest, TypeTool_EventsForDeadKey) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // The log starts empty.
  ASSERT_EQ("", EvalJs(web_contents(), "input_event_log.join(',')"));

  std::string typed_string = "Áñ";

  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                      /*follow_by_enter=*/true);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(
      // Á
      "keydown,keyup,keydown,input,keyup,"
      // ñ
      "keydown,keyup,keydown,input,keyup,"
      // enter (causes submit to "click")
      "keydown,click,keyup",
      EvalJs(web_contents(), "getStableEventLog()"));
}

// Ensure the type tool correctly sends the enter key after input if specified.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest, TypeTool_FollowByEnter) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // The log starts empty.
  ASSERT_EQ("", EvalJs(web_contents(), "input_event_log.join(',')"));

  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);

  // Send 'a' followed by enter. Ensure the click event is seen.
  {
    std::string typed_string = "a";
    std::unique_ptr<ToolRequest> action =
        MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                        /*follow_by_enter=*/true);

    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
  }

  EXPECT_EQ(
      // a
      "keydown,input,keyup,"
      // enter (causes submit to "click")
      "keydown,click,keyup",
      EvalJs(web_contents(), "getStableEventLog()"));

  ASSERT_TRUE(ExecJs(web_contents(), "input_event_log = []"));

  // Send 'b' without an enter. Ensure the click event is _not_ seen.
  {
    std::string typed_string = "b";
    std::unique_ptr<ToolRequest> action =
        MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                        /*follow_by_enter=*/false);

    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
  }

  EXPECT_EQ(
      // backspace (clears previous "a")
      "keydown,input,keyup,"
      // b
      "keydown,input,keyup",
      EvalJs(web_contents(), "getStableEventLog()"));
}

// Ensure the type tool doesn't fail if the keydown event is handled (page
// called preventDefault).
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest,
                       TypeTool_PageHandlesKeyEvents) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> input_id =
      GetDOMNodeId(*main_frame(), "#keyHandlingInput");
  ASSERT_TRUE(input_id);

  std::string typed_string = "abc";
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                      /*follow_by_enter=*/true);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);
}

// Ensure that the default mode is for the type tool to replace any existing
// text in the targeted element.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest, TypeTool_ReplacesText) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_TRUE(ExecJs(web_contents(),
                     "document.getElementById('input').value = 'foo bar'"));
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);

  std::string typed_string = "abc";
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                      /*follow_by_enter=*/false);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);
  EXPECT_EQ(typed_string,
            EvalJs(web_contents(), "document.getElementById('input').value"));
}

// Replacing non-empty text should transition through "" before typing the new
// text so autocomplete widgets that reset on empty see the empty state.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest,
                       TypeTool_ReplaceTransitionsThroughEmpty) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    const input = document.getElementById('input');
    input.value = 'old value';
    window.input_values = [];
    input.addEventListener('input', () => window.input_values.push(input.value));
  )JS"));
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);

  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), "ab",
                      /*follow_by_enter=*/false);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ("ab",
            EvalJs(web_contents(), "document.getElementById('input').value"));
  EXPECT_EQ("|a|ab", EvalJs(web_contents(), "window.input_values.join('|')"));
}

// Clearing a non-empty input with empty text should re-click the input once it
// is empty so focus-on-empty popovers open without an extra click action.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest,
                       TypeTool_ClearClicksWhenEmpty) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    const input = document.getElementById('input');
    input.value = 'old value';
    window.click_values = [];
    input.addEventListener('click', () => window.click_values.push(input.value));
  )JS"));
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);

  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), "",
                      /*follow_by_enter=*/false);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ("",
            EvalJs(web_contents(), "document.getElementById('input').value"));
  EXPECT_EQ("old value|",
            EvalJs(web_contents(), "window.click_values.join('|')"));
}

// Ensure that the type tool still correctly replaces any existing text in the
// targeted element when in a subframe.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest,
                       TypeTool_ReplacesTextInSubframe) {
  const GURL main_frame_url = embedded_https_test_server().GetURL(
      "example.com", "/actor/simple_iframe.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), main_frame_url));

  const GURL subframe_url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(NavigateIframeToURL(web_contents(), "iframe", subframe_url));

  content::RenderFrameHost* subframe =
      content::ChildFrameAt(main_frame(), /*index=*/0);
  ASSERT_TRUE(subframe);
  ASSERT_EQ(main_frame()->GetRenderWidgetHost(),
            subframe->GetRenderWidgetHost());

  ASSERT_TRUE(
      ExecJs(subframe, "document.getElementById('input').value = 'foo bar'"));
  std::optional<int> input_id =
      GetDOMNodeIdFromLocalSubframe(*main_frame(), "#iframe", "#input");
  ASSERT_TRUE(input_id);

  std::string typed_string = "abc";
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*subframe, input_id.value(), typed_string,
                      /*follow_by_enter=*/false);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);
  EXPECT_EQ(typed_string,
            EvalJs(subframe, "document.getElementById('input').value"));
}

// Ensure that if the page moves focus immediately to a different input box, the
// type tool correctly operates on the new input box.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest, TypeTool_FocusMovesFocus) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // Setup the first input box to immediately move focus to the second input
  // box. Ensure the existing text in the second box is replaced.
  ASSERT_TRUE(ExecJs(web_contents(),
                     R"JS(
                        let input = document.getElementById('input');
                        let input2 = document.getElementById('input2');
                        input2.value = 'foo bar';
                        input.addEventListener('focus', () => {
                          input2.focus();
                        });
                      )JS"));
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);

  std::string typed_string = "abc";
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                      /*follow_by_enter=*/false);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  // Since focusing the first input causes the second input to become focused,
  // the tool should operate on the second input.
  EXPECT_EQ("",
            EvalJs(web_contents(), "document.getElementById('input').value"));
  EXPECT_EQ(typed_string,
            EvalJs(web_contents(), "document.getElementById('input2').value"));
}

// Basic test of the TypeTool coordinate target - ensure typed string is entered
// into a node at the coordinate.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest,
                       TypeTool_TextInputAtCoordinate) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/type_input_coordinate.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_TRUE(ExecJs(web_contents(),
                     "document.getElementById('input').ariaDisabled = true"));

  std::string typed_string = "test";
  // Coordinate type targets skip ARIA checks on the normal DOM-event path.
  {
    gfx::Point type_point = gfx::ToFlooredPoint(
        GetCenterCoordinatesOfElementWithId(web_contents(), "input"));
    std::unique_ptr<ToolRequest> action =
        MakeTypeRequest(*active_tab(), type_point, typed_string,
                        /*follow_by_enter=*/true);

    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);

    EXPECT_EQ(typed_string,
              EvalJs(web_contents(), "document.getElementById('input').value"));
  }
  // Type into coordinate of editable div.
  {
    gfx::Point type_point = gfx::ToFlooredPoint(
        GetCenterCoordinatesOfElementWithId(web_contents(), "editableDiv"));
    std::unique_ptr<ToolRequest> action =
        MakeTypeRequest(*active_tab(), type_point, typed_string,
                        /*follow_by_enter=*/true);

    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);

    EXPECT_EQ(typed_string,
              EvalJs(web_contents(),
                     "document.getElementById('editableDiv').textContent"));
  }
}

// Ensure the type tool correctly sends the events to element at the
// coordinates.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest,
                       TypeTool_EventsSentToCoordinates) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/type_input_coordinate.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // The log starts empty.
  ASSERT_EQ("", EvalJs(web_contents(), "input_event_log.join(',')"));

  // Send event to an editable div.
  {
    gfx::Point type_point = gfx::ToFlooredPoint(
        GetCenterCoordinatesOfElementWithId(web_contents(), "editableDiv"));

    // Send 'a'. Ensure a click event is observed first on element at the
    // coordinate.
    std::string typed_string = "a";
    std::unique_ptr<ToolRequest> action =
        MakeTypeRequest(*active_tab(), type_point, typed_string,
                        /*follow_by_enter=*/false);

    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);

    EXPECT_EQ(
        // click
        "mousedown(" + type_point.ToString() + "),mouseup(" +
            type_point.ToString() + "),click(" + type_point.ToString() +
            "),"
            // a
            "keydown,input,keyup",
        EvalJs(web_contents(), "input_event_log.join(',')"));
  }

  ASSERT_TRUE(ExecJs(web_contents(), "input_event_log = []"));

  // Send event to a focusable but not editable div.
  {
    gfx::Point type_point = gfx::ToFlooredPoint(
        GetCenterCoordinatesOfElementWithId(web_contents(), "focusableDiv"));

    // Send 'a'. Ensure a click event is observed first on element at the
    // coordinate.
    std::string typed_string = "a";
    std::unique_ptr<ToolRequest> action =
        MakeTypeRequest(*active_tab(), type_point, typed_string,
                        /*follow_by_enter=*/false);

    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);

    EXPECT_EQ(
        // click
        "mousedown(" + type_point.ToString() + "),mouseup(" +
            type_point.ToString() + "),click(" + type_point.ToString() +
            "),"
            // a
            "keydown,keyup",
        EvalJs(web_contents(), "input_event_log.join(',')"));
  }
}

// Ensure the type tool correctly sends the events to an unfocusable element at
// the coordinates.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest,
                       TypeTool_EventsSentToUnfocusableCoordinate) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/type_input_coordinate.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // The log starts empty.
  ASSERT_EQ("", EvalJs(web_contents(), "input_event_log.join(',')"));

  // Set coordinate to an unfocusable div.

  gfx::Point type_point = gfx::ToFlooredPoint(
      GetCenterCoordinatesOfElementWithId(web_contents(), "unfocusableDiv"));

  // Send 'a'. Ensure a click event is observed first on element at the
  // coordinate.
  std::string typed_string = "a";
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*active_tab(), type_point, typed_string,
                      /*follow_by_enter=*/false);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  // Only the click is handled by the node at coordinate.
  EXPECT_EQ(
      // click
      "mousedown(" + type_point.ToString() + "),mouseup(" +
          type_point.ToString() + "),click(" + type_point.ToString() + ")",
      EvalJs(web_contents(), "input_event_log.join(',')"));
  // The keydown and keyup event will go to the body now that div is
  // unfocusable.
  EXPECT_EQ(
      // a
      "keydown,keyup",
      EvalJs(web_contents(), "body_input_event_log.join(',')"));
}

// Ensure the type tool will fail if target coordinate is offscreen.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest,
                       TypeTool_SentToOffScreenCoordinates) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/type_input_coordinate.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // The log starts empty.
  ASSERT_EQ("", EvalJs(web_contents(), "input_event_log.join(',')"));

  // Send 'a' to an offscreen coordinate and observe failure.
  std::string typed_string = "a";
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*active_tab(), gfx::Point(-1, 0), typed_string,
                      /*follow_by_enter=*/false);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kCoordinatesOutOfBounds);

  EXPECT_EQ("", EvalJs(web_contents(), "input_event_log.join(',')"));
}

// Ensure the type tool can send a type action to a DOMNodeId that isn't
// an editable.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest,
                       TypeTool_DomNodeIdTargetsNonEditable) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/type_non_input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // The log starts empty.
  ASSERT_EQ("", EvalJs(web_contents(), "input_event_log.join(',')"));

  // The focusable div is not an editable context
  std::string typed_string = "abc";
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#focusableDiv");
  ASSERT_TRUE(input_id);
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                      /*follow_by_enter=*/false);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(
      // a
      "keydown[a],keypress[a],keyup[a],"
      // b
      "keydown[b],keypress[b],keyup[b],"
      // c
      "keydown[c],keypress[c],keyup[c]",
      EvalJs(web_contents(), "input_event_log.join(',')"));
}

class ActorTypeToolIncrementalTypingBrowserTest
    : public ActorTypeToolBrowserTest {
 public:
  ActorTypeToolIncrementalTypingBrowserTest() {
    feature_list_.InitAndEnableFeature(features::kGlicActorIncrementalTyping);
  }
  ~ActorTypeToolIncrementalTypingBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Ensure the type tool emits events at the expected intervals when typing
// incrementally.
IN_PROC_BROWSER_TEST_F(ActorTypeToolIncrementalTypingBrowserTest,
                       TypeTool_IncrementalTyping) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // The log starts empty.
  ASSERT_EQ("", EvalJs(web_contents(), "input_event_log.join(',')"));

  const std::string_view typed_string = "Test";
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                      /*follow_by_enter=*/false);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  // Check that the events are what we expect.
  ASSERT_EQ(
      "keydown,input,keyup,"  // T
      "keydown,input,keyup,"  // e
      "keydown,input,keyup,"  // s
      "keydown,input,keyup",  // t
      EvalJs(web_contents(), "getStableEventLog()"));

  base::ListValue timestamps =
      EvalJs(web_contents(), "getStableEventLogTimes()").TakeValue().TakeList();

  // There are 3 events per character (keydown, input, keyup).
  ASSERT_EQ(timestamps.size(), typed_string.length() * 3);

  // Check that the time between events is what we expect.
  for (size_t i = 0; i < typed_string.length(); ++i) {
    const double key_down_ts = timestamps[i * 3].GetDouble();
    const double key_up_ts = timestamps[i * 3 + 2].GetDouble();
    const base::TimeDelta key_down_to_up_delta =
        base::Milliseconds(key_up_ts - key_down_ts);

    // Check the delay between keydown and keyup.
    EXPECT_GE(key_down_to_up_delta, features::kGlicActorKeyDownDuration.Get());

    // Check the delay between this character's keyup and the next character's
    // keydown.
    if (i < typed_string.length() - 1) {
      const double next_key_down_ts = timestamps[(i + 1) * 3].GetDouble();
      const base::TimeDelta key_up_to_down_delta =
          base::Milliseconds(next_key_down_ts - key_up_ts);
      EXPECT_GE(key_up_to_down_delta, features::kGlicActorKeyUpDuration.Get());
    }
  }
}

// Ensure the type tool functions when typing long string. It should boost the
// typing speed but testing the speed is going to be flaky. Ensure we at least
// have coverage that it works.
IN_PROC_BROWSER_TEST_F(ActorTypeToolIncrementalTypingBrowserTest,
                       TypeTool_IncrementalTypingLong) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  const std::string typed_string(
      features::kGlicActorIncrementalTypingLongTextThreshold.Get() + 1ul, 'a');
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                      /*follow_by_enter=*/false);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(typed_string,
            EvalJs(web_contents(), "document.getElementById('input').value"));
}

class ActorTypeToolBrowserTestWithLongDelay : public ActorTypeToolBrowserTest {
 public:
  ActorTypeToolBrowserTestWithLongDelay() {
    feature_list_.InitWithFeaturesAndParameters(
        {{::features::kGlicActor, {}},
         {::features::kGlicActorIncrementalTyping,
          {{::features::kGlicActorKeyDownDuration.name, "10s"}}},
         {features::kGlicActorPolicyControlExemption, {}}},
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Ensure the type tool functions when typing very long string past the paste
// threshold. The typing delay was set very long so the fact that action
// finishes before time out indicates the usage of direct paste for long text.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTestWithLongDelay,
                       TypeTool_IncrementalTypingLongTextPaste) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  const std::string typed_string(
      features::kGlicActorIncrementalTypingLongTextPasteThreshold.Get() + 1ul,
      'a');
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                      /*follow_by_enter=*/false);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(typed_string,
            EvalJs(web_contents(), "document.getElementById('input').value"));
}

// Ensure the long-text PasteText fallback also presses Enter when
// follow_by_enter is true.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTestWithLongDelay,
                       TypeTool_IncrementalTypingLongTextPasteFollowByEnter) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  const std::string typed_string(
      features::kGlicActorIncrementalTypingLongTextPasteThreshold.Get() + 1ul,
      'a');
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                      /*follow_by_enter=*/true);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(typed_string,
            EvalJs(web_contents(), "document.getElementById('input').value"));
  EXPECT_EQ("input,keydown,click,keyup",
            EvalJs(web_contents(), "getStableEventLog()"));
}

// Ensure the type tool delays the final enter key by the expected amount.
IN_PROC_BROWSER_TEST_F(ActorTypeToolIncrementalTypingBrowserTest,
                       TypeTool_FollowByEnterDelay) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // The log starts empty.
  ASSERT_EQ("", EvalJs(web_contents(), "input_event_log.join(',')"));

  const std::string_view typed_string = "x";
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#input");
  ASSERT_TRUE(input_id);
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), input_id.value(), typed_string,
                      /*follow_by_enter=*/true);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  // Check that the events are what we expect.
  ASSERT_EQ(
      "keydown,input,keyup,"  // x
      "keydown,click,keyup",  // <enter>
      EvalJs(web_contents(), "getStableEventLog()"));

  base::ListValue timestamps =
      EvalJs(web_contents(), "getStableEventLogTimes()").TakeValue().TakeList();

  // 3 events for the 'x' char and 3 events for the <enter>.
  ASSERT_EQ(timestamps.size(), 6ul);

  const double x_key_up_ts = timestamps[2].GetDouble();
  const double enter_key_down_ts = timestamps[3].GetDouble();

  const base::TimeDelta x_up_to_enter_down_delta =
      base::Milliseconds(enter_key_down_ts - x_key_up_ts);

  // Check the delay between keydown and keyup.
  EXPECT_GE(x_up_to_enter_down_delta, kActorTypeToolEnterDelayParam.Get());
}

// Verifies kActorTypeToolKeyboardSelectAll is disabled by default and virtual
// editors do not receive a Select-All keyboard chord when the flag is off.
IN_PROC_BROWSER_TEST_F(ActorTypeToolBrowserTest,
                       TypeTool_KeyboardSelectAllDisabledByDefault) {
  EXPECT_FALSE(base::FeatureList::IsEnabled(kActorTypeToolKeyboardSelectAll));

  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/type_virtual_editor.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> editor_id = GetDOMNodeId(*main_frame(), "#ve-empty");
  ASSERT_TRUE(editor_id);
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), *editor_id, "new",
                      /*follow_by_enter=*/false);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(0, EvalJs(web_contents(), "window.editors.empty.chordCount"));
  EXPECT_EQ("initialnew line",
            EvalJs(web_contents(), "window.editors.empty.modelText"));
}

class ActorTypeToolKeyboardSelectAllBrowserTest
    : public ActorTypeToolBrowserTest {
 public:
  ActorTypeToolKeyboardSelectAllBrowserTest() {
    feature_list_.InitAndEnableFeature(kActorTypeToolKeyboardSelectAll);
  }
  ~ActorTypeToolKeyboardSelectAllBrowserTest() override = default;

 protected:
  void NavigateToVirtualEditor() {
    const GURL url = embedded_https_test_server().GetURL(
        "example.com", "/actor/type_virtual_editor.html");
    ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  }

  gfx::Point CenterOf(const std::string& id) {
    return gfx::ToFlooredPoint(
        GetCenterCoordinatesOfElementWithId(web_contents(), id));
  }

  void TypeAtNode(const std::string& selector,
                  std::string_view text,
                  bool follow_by_enter = false) {
    std::optional<int> node_id = GetDOMNodeId(*main_frame(), selector);
    ASSERT_TRUE(node_id) << selector;
    std::unique_ptr<ToolRequest> action =
        MakeTypeRequest(*main_frame(), *node_id, text, follow_by_enter);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
  }

  void TypeAtCoord(const std::string& id,
                   std::string_view text,
                   bool follow_by_enter = false) {
    std::unique_ptr<ToolRequest> action =
        MakeTypeRequest(*active_tab(), CenterOf(id), text, follow_by_enter);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
  }

  void ExpectChordEvent(const base::DictValue& event,
                        std::string_view expected_type) {
#if BUILDFLAG(IS_MAC)
    constexpr bool kExpectMeta = true;
    constexpr bool kExpectCtrl = false;
#else
    constexpr bool kExpectMeta = false;
    constexpr bool kExpectCtrl = true;
#endif
    EXPECT_EQ(expected_type, event.FindStr("type"));
    EXPECT_EQ("a", event.FindStr("key"));
    EXPECT_EQ("KeyA", event.FindStr("code"));
    EXPECT_EQ(65, event.FindInt("keyCode"));
    EXPECT_EQ(kExpectMeta, event.FindBool("metaKey"));
    EXPECT_EQ(kExpectCtrl, event.FindBool("ctrlKey"));
    EXPECT_EQ(false, event.FindBool("shiftKey"));
    EXPECT_EQ(false, event.FindBool("altKey"));
    EXPECT_EQ(true, event.FindBool("isTrusted"));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// 1. Typed replace via coordinate and container DOMNodeId, verifying exact
// chord event properties, zero chord keypress events, and no stray 'a'.
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllBrowserTest,
                       TypedReplaceAndExactChordEvents) {
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());

  // Coordinate target.
  ASSERT_NO_FATAL_FAILURE(TypeAtCoord("ve-empty-line", "hi"));
  EXPECT_EQ("hi", EvalJs(web_contents(), "window.editors.empty.modelText"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.editors.empty.chordCount"));
  EXPECT_EQ(0,
            EvalJs(web_contents(), "window.editors.empty.chordKeypressCount"));

  base::ListValue log = EvalJs(web_contents(), "window.editors.empty.keyLog")
                            .TakeValue()
                            .TakeList();
  ASSERT_GE(log.size(), 4u);
  ASSERT_TRUE(log[0].is_dict());
  ASSERT_TRUE(log[1].is_dict());
  ASSERT_TRUE(log[2].is_dict());
  ExpectChordEvent(log[0].GetDict(), "keydown");
  ExpectChordEvent(log[1].GetDict(), "keyup");
  // No keypress between chord keydown/keyup and the prepended Backspace.
  EXPECT_EQ("keydown", log[2].GetDict().FindStr("type"));
  EXPECT_EQ("Backspace", log[2].GetDict().FindStr("key"));

  // Container DOMNodeId target.
  ASSERT_TRUE(
      ExecJs(web_contents(), "window.editors.empty.reset('second text', 4)"));
  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#ve-empty", "ok"));
  EXPECT_EQ("ok", EvalJs(web_contents(), "window.editors.empty.modelText"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.editors.empty.chordCount"));
  EXPECT_EQ(0,
            EvalJs(web_contents(), "window.editors.empty.chordKeypressCount"));
}

// 2. Multiline and >200-char PasteTextFallback sends chord -> Backspace ->
// synthetic paste and replaces the entire virtual model instead of splicing.
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllBrowserTest,
                       PasteTextFallbackMultilineAndLongText) {
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());

  const std::string multiline = "sequenceDiagram\n  A->>B: hi\n  B-->>A: bye";
  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#ve-empty", multiline));
  EXPECT_EQ(multiline,
            EvalJs(web_contents(), "window.editors.empty.modelText"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.editors.empty.chordCount"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.editors.empty.pasteCount"));
  EXPECT_EQ("",
            EvalJs(web_contents(), "window.editors.empty.modelWhenPasteSeen"));
  EXPECT_EQ("keydown:a,keyup:a,keydown:Backspace,keyup:Backspace,paste",
            EvalJs(web_contents(),
                   "window.editors.empty.keyLog.map(e => e.type === 'paste' ? "
                   "'paste' : `${e.type}:${e.key}`).join(',')"));

  // >200-char single-line text also routes through PasteTextFallback.
  ASSERT_TRUE(
      ExecJs(web_contents(), "window.editors.empty.reset('flowchart TD', 5)"));
  const std::string long_text(
      features::kGlicActorIncrementalTypingLongTextPasteThreshold.Get() + 20,
      'x');
  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#ve-empty", long_text));
  EXPECT_EQ(long_text,
            EvalJs(web_contents(), "window.editors.empty.modelText"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.editors.empty.chordCount"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.editors.empty.pasteCount"));
  EXPECT_EQ("",
            EvalJs(web_contents(), "window.editors.empty.modelWhenPasteSeen"));
}

// 3. Empty string "" and single space " " clear the virtual model with no
// spurious post-clear re-click on the empty-proxy editor.
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllBrowserTest,
                       EmptyAndSpaceTextClear) {
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());

  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#ve-empty", ""));
  EXPECT_EQ("", EvalJs(web_contents(), "window.editors.empty.modelText"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.editors.empty.chordCount"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.editors.empty.clickCount"));

  ASSERT_TRUE(
      ExecJs(web_contents(), "window.editors.empty.reset('initial line', 4)"));
  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#ve-empty", " "));
  EXPECT_EQ(" ", EvalJs(web_contents(), "window.editors.empty.modelText"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.editors.empty.chordCount"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.editors.empty.clickCount"));
}

// 4. Command-trigger prefix ("\math-container"): Backspace clears the model
// before '\' is delivered.
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllBrowserTest,
                       CommandTriggerBackslashPrefix) {
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());
  ASSERT_TRUE(
      ExecJs(web_contents(), "window.editors.empty.reset('Powerful', 2)"));

  ASSERT_NO_FATAL_FAILURE(TypeAtCoord("ve-empty-line", "\\math-container"));
  EXPECT_EQ(false, EvalJs(web_contents(),
                          "window.editors.empty.backslashSawNonEmpty"));
  EXPECT_EQ("", EvalJs(web_contents(),
                       "window.editors.empty.modelWhenBackslashSeen"));
  EXPECT_EQ("\\math-container",
            EvalJs(web_contents(), "window.editors.empty.modelText"));
}

// 5. Non-empty hidden <textarea> proxy (CodeMirror 5 shape): replaces full
// model with no spurious pre-chord or fallback SelectAll on the textarea.
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllBrowserTest,
                       NonEmptyHiddenTextareaProxy) {
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());

  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#ve-nonempty", "<p>new</p>"));
  EXPECT_EQ("<p>new</p>",
            EvalJs(web_contents(), "window.editors.nonempty.modelText"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.editors.nonempty.chordCount"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.editors.nonempty.selectCount"));
  EXPECT_EQ(0,
            EvalJs(web_contents(), "window.editors.nonempty.selectStartCount"));
  EXPECT_EQ(false, EvalJs(web_contents(),
                          "window.editors.nonempty.proxySelectedDuringChord"));
  EXPECT_EQ(false,
            EvalJs(web_contents(),
                   "window.editors.nonempty.proxySelectedBeforeBackspace"));
}

// 6. Clicking a line <span> that detaches/re-renders on mousedown still sends
// the chord and replaces the virtual model.
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllBrowserTest,
                       DetachedClickedLineSpanOnMousedown) {
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());

  ASSERT_NO_FATAL_FAILURE(TypeAtCoord("ve-detach-line", "fresh"));
  EXPECT_EQ(true, EvalJs(web_contents(), "window.editors.detach.detachedLine"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.editors.detach.chordCount"));
  EXPECT_EQ("fresh", EvalJs(web_contents(), "window.editors.detach.modelText"));
}

// 7. kAppend and kPrepend modes skip the chord and preserve the existing
// virtual model.
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllBrowserTest,
                       AppendAndPrependSkipChord) {
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());

  for (TypeToolRequest::Mode mode :
       {TypeToolRequest::Mode::kAppend, TypeToolRequest::Mode::kPrepend}) {
    ASSERT_TRUE(
        ExecJs(web_contents(), "window.editors.empty.reset('keep', 4)"));
    std::unique_ptr<ToolRequest> action = std::make_unique<TypeToolRequest>(
        ActorSurfaceHandle::From(active_tab()->GetHandle()),
        PageTarget(CenterOf("ve-empty-line")), "!", /*follow_by_enter=*/false,
        mode);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);

    EXPECT_EQ(0, EvalJs(web_contents(), "window.editors.empty.chordCount"));
    EXPECT_EQ("keep!",
              EvalJs(web_contents(), "window.editors.empty.modelText"));
  }
}

// 8. Plain /actor/input.html #input and #keyHandlingInput, plus directly
// clicked <textarea> and contenteditable, receive no chord in default
// proxy_or_virtual scope.
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllBrowserTest,
                       PlainInputsAndDirectEditablesUnchanged) {
  const GURL input_url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), input_url));

  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#input", "ab", /*follow_by_enter=*/true));
  EXPECT_EQ(
      "keydown,input,keyup,"
      "keydown,input,keyup,"
      "keydown,click,keyup",
      EvalJs(web_contents(), "getStableEventLog()"));

  ASSERT_TRUE(ExecJs(web_contents(), "input_event_log = []"));
  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#input", "c", /*follow_by_enter=*/false));
  EXPECT_EQ(
      "keydown,input,keyup,"
      "keydown,input,keyup",
      EvalJs(web_contents(), "getStableEventLog()"));
  EXPECT_EQ("c",
            EvalJs(web_contents(), "document.getElementById('input').value"));

  // #keyHandlingInput appends e.key on every keydown; no 'a' chord or Backspace
  // should be delivered.
  ASSERT_NO_FATAL_FAILURE(
      TypeAtNode("#keyHandlingInput", "abc", /*follow_by_enter=*/true));
  EXPECT_EQ("abcEnter",
            EvalJs(web_contents(),
                   "document.getElementById('keyHandlingInput').value"));

  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());
  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#direct-textarea", "new ta"));
  EXPECT_EQ(0,
            EvalJs(web_contents(), "window.directChords['direct-textarea']"));
  EXPECT_EQ("new ta",
            EvalJs(web_contents(),
                   "document.getElementById('direct-textarea').value"));

  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#direct-ce", "new ce"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.directChords['direct-ce']"));
  EXPECT_EQ("new ce",
            EvalJs(web_contents(),
                   "document.getElementById('direct-ce').textContent"));
}

// 9a. <canvas> surfaces skip the chord (via coordinate and wrapper DOMNodeId).
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllBrowserTest,
                       CanvasSurfaceGuards) {
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());

  ASSERT_NO_FATAL_FAILURE(TypeAtCoord("canvas-surface", "z"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.canvasState.chordCount"));
  EXPECT_EQ("A1,B1", EvalJs(web_contents(), "window.canvasState.cells"));

  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#canvas-wrapper", "z"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.canvasState.chordCount"));
  EXPECT_EQ("A1,B1", EvalJs(web_contents(), "window.canvasState.cells"));
}

// 9b. ARIA grid/gridcell surfaces skip the chord, including when a gridcell
// child <span> detaches on mousedown (targeted by coordinate so the resolved
// node also detaches).
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllBrowserTest,
                       GridSurfaceGuards) {
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());

  ASSERT_NO_FATAL_FAILURE(TypeAtCoord("grid-only-span", "z"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.gridState.chordCount"));
  EXPECT_EQ("A1,B1", EvalJs(web_contents(), "window.gridState.cells"));

  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#grid-cell", "z"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.gridState.chordCount"));
  EXPECT_EQ("A1,B1", EvalJs(web_contents(), "window.gridState.cells"));

  ASSERT_NO_FATAL_FAILURE(TypeAtCoord("grid-detach-span", "z"));
  EXPECT_EQ(true, EvalJs(web_contents(), "window.gridState.detachedSpan"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.gridState.chordCount"));
  EXPECT_EQ("A1,B1", EvalJs(web_contents(), "window.gridState.cells"));

  // Multi-token ARIA role lists (both fallback and leading matching tokens).
  ASSERT_TRUE(
      ExecJs(web_contents(),
             "document.getElementById('grid-surface').setAttribute('role', "
             "'custom grid');"));
  ASSERT_NO_FATAL_FAILURE(TypeAtCoord("grid-only-span", "z"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.gridState.chordCount"));
  EXPECT_EQ("A1,B1", EvalJs(web_contents(), "window.gridState.cells"));

  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    document.getElementById('grid-surface').removeAttribute('role');
    document.getElementById('grid-cell').setAttribute('role', 'gridcell cell');
  )JS"));
  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#grid-cell", "z"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.gridState.chordCount"));
  EXPECT_EQ("A1,B1", EvalJs(web_contents(), "window.gridState.cells"));
}

// 9c. Cross-frame iframe focus and wrapper <div>s landing on an inner <input>
// skip the chord, while a legacy <table><td>-wrapped virtual editor still
// receives it.
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllBrowserTest,
                       CrossFrameWrapperAndTableGuards) {
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());

  // Cross-frame same-origin iframe focus (Docs-style proxy).
  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#cross-frame-surface", "z"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.crossFrameState.chordCount"));
  EXPECT_EQ("doc text",
            EvalJs(web_contents(), "window.crossFrameState.modelText"));
  EXPECT_EQ("z",
            EvalJs(web_contents(),
                   "document.getElementById('cross-frame-iframe')"
                   ".contentDocument.getElementById('inner-ce').textContent"));

  // Wrapper <div> whose click lands directly on its inner <input>.
  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#input-wrapper", "new"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.directChords['wrapped-input']"));
  EXPECT_EQ("new", EvalJs(web_contents(),
                          "document.getElementById('wrapped-input').value"));

  // Legacy <table><tr><td>-wrapped virtual editor is NOT excluded.
  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#ve-table", "replaced"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.editors.table.chordCount"));
  EXPECT_EQ("replaced",
            EvalJs(web_contents(), "window.editors.table.modelText"));
}

// 9d. Readonly, <input readonly role="textbox">, and disabled inputs skip the
// chord.
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllBrowserTest,
                       ReadonlyAndDisabledGuards) {
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());

  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#readonly-input", "z"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.directChords['readonly-input']"));
  EXPECT_EQ("keep", EvalJs(web_contents(),
                           "document.getElementById('readonly-input').value"));

  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#readonly-role-textbox", "z"));
  EXPECT_EQ(0, EvalJs(web_contents(),
                      "window.directChords['readonly-role-textbox']"));
  EXPECT_EQ("keep",
            EvalJs(web_contents(),
                   "document.getElementById('readonly-role-textbox').value"));

  std::optional<int> disabled_id =
      GetDOMNodeId(*main_frame(), "#disabled-input");
  ASSERT_TRUE(disabled_id);
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), *disabled_id, "z",
                      /*follow_by_enter=*/false);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kElementDisabled);
  EXPECT_EQ(0, EvalJs(web_contents(), "window.directChords['disabled-input']"));
  EXPECT_EQ("keep", EvalJs(web_contents(),
                           "document.getElementById('disabled-input').value"));
}

// 10. Handlerless hidden <textarea> proxy clears cleanly with no stray 'a',
// and <label> -> naive digit-only <input> clears via the kHandledApplication
// SelectAll fallback.
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllBrowserTest,
                       HandlerlessProxyAndDigitOnlyLabelFallback) {
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());

  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#handlerless-surface", "new"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.handlerlessState.chordCount"));
  EXPECT_EQ("new",
            EvalJs(web_contents(),
                   "document.getElementById('handlerless-proxy').value"));

  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#digit-label", "678"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.digitState.chordCount"));
  EXPECT_EQ(true, EvalJs(web_contents(), "window.digitState.preventedChord"));
  EXPECT_EQ("678", EvalJs(web_contents(),
                          "document.getElementById('digit-input').value"));
}

// 11. Directly-clicked non-contenteditable role="textbox": handled replace and
// "" clear (no whole-page selection, no post-clear re-click), unhandled
// Unselect cleanup, and multiline skip so PasteText cannot wipe the editor.
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllBrowserTest,
                       NonContentEditableRoleTextbox) {
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());

  // (a) Handled replace and "" clear (including when chord creates a DOM
  // selection so the post_is_native_editable guard on click_after_clear runs).
  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#role-tb-handled", "updated"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.roleTbHandled.chordCount"));
  EXPECT_EQ("updated",
            EvalJs(web_contents(), "window.roleTbHandled.modelText"));
  EXPECT_EQ("", EvalJs(web_contents(), "window.getSelection().toString()"));

  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    window.roleTbHandled.clickCount = 0;
    window.roleTbHandled.selectDomOnChord = true;
  )JS"));
  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#role-tb-handled", ""));
  EXPECT_EQ("", EvalJs(web_contents(), "window.roleTbHandled.modelText"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.roleTbHandled.clickCount"));
  EXPECT_EQ("", EvalJs(web_contents(), "window.getSelection().toString()"));

  // (b) Unhandled Ctrl+A/Cmd+A leaves no lingering whole-page DOM selection.
  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#role-tb-unhandled", "x"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.roleTbUnhandled.chordCount"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.roleTbUnhandled.backspaceCount"));
  EXPECT_EQ("", EvalJs(web_contents(), "window.getSelection().toString()"));
  EXPECT_EQ(true, EvalJs(web_contents(), "window.getSelection().isCollapsed"));

  // (c) Multiline text (!can_simulate_typing) skips the chord and does not wipe
  // the non-contenteditable role="textbox".
  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    window.roleTbHandled.modelText = 'preserve me';
    window.roleTbHandled.chordCount = 0;
    window.roleTbHandled.selectDomOnChord = false;
    document.getElementById('role-tb-handled').textContent = 'preserve me';
  )JS"));
  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#role-tb-handled", "line1\nline2"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.roleTbHandled.chordCount"));
  EXPECT_EQ("preserve me",
            EvalJs(web_contents(), "window.roleTbHandled.modelText"));
}

// 12. Post-chord focus changes:
// (a) chord keydown moves focus to non-editable with had_selection == true ->
//     no Backspace prepended;
// (b) chord keydown moves focus to a second <textarea> during PasteTextFallback
//     -> paste lands in second <textarea>;
// (c) Backspace keydown blurs to body during PasteTextFallback -> returns
//     kTypeUnsupportedCharacters cleanly;
// (d) chord keydown moves focus to a non-contenteditable role="textbox" during
//     PasteTextFallback -> returns kTypeUnsupportedCharacters without wiping
//     the textbox.
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllBrowserTest,
                       PostChordFocusChanges) {
  // (a) Blur to non-editable sink while keeping a non-empty DOM selection.
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());
  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    window.sawBackspace = false;
    window.sinkKeys = [];
    const proxy = document.getElementById('ve-empty-proxy');
    const sink = document.getElementById('non-editable-sink');
    document.addEventListener('keydown', e => {
      if (e.key === 'Backspace') window.sawBackspace = true;
    }, true);
    sink.addEventListener('keydown', e => window.sinkKeys.push(e.key));
    proxy.addEventListener('keydown', e => {
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'a') {
        sink.focus();
        window.getSelection().selectAllChildren(
            document.getElementById('selection-text'));
      }
    });
  )JS"));
  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#ve-empty", "xy"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.editors.empty.chordCount"));
  EXPECT_EQ("selectable",
            EvalJs(web_contents(), "window.getSelection().toString()"));
  EXPECT_EQ(false, EvalJs(web_contents(), "window.sawBackspace"));
  EXPECT_EQ("x,y", EvalJs(web_contents(), "window.sinkKeys.join(',')"));

  // (b) Chord keydown moves focus to #second-textarea during PasteTextFallback.
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());
  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    const proxy = document.getElementById('ve-empty-proxy');
    const second = document.getElementById('second-textarea');
    proxy.addEventListener('keydown', e => {
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'a') {
        second.focus();
      }
    });
  )JS"));
  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#ve-empty", "line1\nline2"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.editors.empty.pasteCount"));
  EXPECT_EQ("line1\nline2",
            EvalJs(web_contents(),
                   "document.getElementById('second-textarea').value"));

  // (c) Backspace keydown blurs to body during PasteTextFallback.
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());
  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    const proxy = document.getElementById('ve-empty-proxy');
    proxy.addEventListener('keydown', e => {
      if (e.key === 'Backspace') {
        proxy.blur();
      }
    });
  )JS"));
  std::optional<int> editor_id = GetDOMNodeId(*main_frame(), "#ve-empty");
  ASSERT_TRUE(editor_id);
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), *editor_id, "line1\nline2",
                      /*follow_by_enter=*/false);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kTypeUnsupportedCharacters);
  EXPECT_EQ(0, EvalJs(web_contents(), "window.editors.empty.pasteCount"));

  // (d) Chord keydown moves focus to a non-contenteditable role="textbox"
  // during PasteTextFallback.
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());
  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    const proxy = document.getElementById('ve-empty-proxy');
    const roleTb = document.getElementById('role-tb-handled');
    proxy.addEventListener('keydown', e => {
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'a') {
        roleTb.focus();
      }
    });
  )JS"));
  std::optional<int> role_tb_editor_id =
      GetDOMNodeId(*main_frame(), "#ve-empty");
  ASSERT_TRUE(role_tb_editor_id);
  std::unique_ptr<ToolRequest> role_tb_action =
      MakeTypeRequest(*main_frame(), *role_tb_editor_id, "line1\nline2",
                      /*follow_by_enter=*/false);
  ActResultFuture role_tb_result;
  actor_task().Act(ToRequestList(role_tb_action), role_tb_result.GetCallback());
  ExpectErrorResult(role_tb_result,
                    mojom::ActionResultCode::kTypeUnsupportedCharacters);
  EXPECT_EQ(0, EvalJs(web_contents(), "window.editors.empty.pasteCount"));
  EXPECT_EQ("hello world",
            EvalJs(web_contents(), "window.roleTbHandled.modelText"));
}

// Hidden-proxy EditContext editor: Blink forces user-modify: read-write on
// EditContext hosts, so IsNativeEditable() returns true. Under
// proxy_or_virtual, the hidden proxy receives the chord for both typed replace
// and multiline PasteTextFallback (chord -> Backspace -> synthetic paste).
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllBrowserTest,
                       EditContextProxyEditor) {
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());

  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#ve-editcontext", "ok"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.editContextEditor.chordCount"));
  EXPECT_EQ("ok", EvalJs(web_contents(), "window.editContextEditor.modelText"));

  ASSERT_TRUE(ExecJs(web_contents(),
                     "window.editContextEditor.reset('initial ec', 7)"));
  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#ve-editcontext", "line1\nline2"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.editContextEditor.chordCount"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.editContextEditor.pasteCount"));
  EXPECT_EQ("", EvalJs(web_contents(),
                       "window.editContextEditor.modelWhenPasteSeen"));
  EXPECT_EQ("line1\nline2",
            EvalJs(web_contents(), "window.editContextEditor.modelText"));
}

// Directly-clicked EditContext host: Blink sets user-modify: read-write on
// EditContext hosts (so IsNativeEditable() returns true and PasteTextFallback
// remains enabled), but GetKeyboardSelectAllSkipReason() exempts active
// EditContext hosts from "directly_targeted_native" under proxy_or_virtual.
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllBrowserTest,
                       EditContextDirectEditor) {
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());

  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#direct-editcontext", "ok"));
  EXPECT_EQ("direct-editcontext",
            EvalJs(web_contents(), "document.activeElement.id"));
  EXPECT_EQ(
      1, EvalJs(web_contents(), "window.directEditContextEditor.chordCount"));
  EXPECT_EQ("ok",
            EvalJs(web_contents(), "window.directEditContextEditor.modelText"));

  ASSERT_TRUE(
      ExecJs(web_contents(),
             "window.directEditContextEditor.reset('initial direct ec', 7)"));
  ASSERT_NO_FATAL_FAILURE(
      TypeAtCoord("direct-editcontext-line", "line1\nline2"));
  EXPECT_EQ("direct-editcontext",
            EvalJs(web_contents(), "document.activeElement.id"));
  EXPECT_EQ(
      1, EvalJs(web_contents(), "window.directEditContextEditor.chordCount"));
  EXPECT_EQ(
      1, EvalJs(web_contents(), "window.directEditContextEditor.pasteCount"));
  EXPECT_EQ("", EvalJs(web_contents(),
                       "window.directEditContextEditor.modelWhenPasteSeen"));
  EXPECT_EQ("line1\nline2",
            EvalJs(web_contents(), "window.directEditContextEditor.modelText"));
}

#if !BUILDFLAG(IS_ANDROID)
// An open PagePopup skips the chord with reason "page_popup_open". Because
// WebFrameWidgetImpl cancels pre-existing popups on left mousedown and routes
// key events to an open popup, open a date picker from the focusing click's
// `click` handler and assert the journal entry directly (not just chordCount).
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllBrowserTest,
                       OpenPagePopupSkipsChord) {
  ASSERT_NO_FATAL_FAILURE(NavigateToVirtualEditor());
  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    const dateInput = document.createElement('input');
    dateInput.type = 'date';
    dateInput.id = 'popup-date';
    document.body.appendChild(dateInput);
    window.showPickerError = null;
    document.getElementById('ve-empty').addEventListener('click', () => {
      try {
        dateInput.showPicker();
      } catch (err) {
        window.showPickerError = String(err);
      }
    });
  )JS"));

  ActorJournalRecorder journal_recorder(actor_keyed_service().GetJournal());
  std::optional<int> editor_id = GetDOMNodeId(*main_frame(), "#ve-empty");
  ASSERT_TRUE(editor_id);
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), *editor_id, "z",
                      /*follow_by_enter=*/false);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ASSERT_TRUE(result.Wait());

  EXPECT_EQ(base::Value(), EvalJs(web_contents(), "window.showPickerError"));
  EXPECT_EQ("ve-empty-proxy",
            EvalJs(web_contents(), "document.activeElement.id"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.editors.empty.chordCount"));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !journal_recorder
                .GetEntries("TypeTool::Execute::KeyboardSelectAllSkipped")
                .empty() ||
           !journal_recorder.GetEntries("TypeTool::Execute::KeyboardSelectAll")
                .empty() ||
           !journal_recorder
                .GetEntries("TypeTool::Execute::FocusElementNotEditable")
                .empty() ||
           !journal_recorder.GetEntries("TypeTool::Execute::NoFocusElement")
                .empty();
  }));
  EXPECT_TRUE(
      journal_recorder.GetEntries("TypeTool::Execute::KeyboardSelectAll")
          .empty());
  const std::vector<ActorJournalRecorder::Entry> skipped =
      journal_recorder.GetEntries(
          "TypeTool::Execute::KeyboardSelectAllSkipped");
  ASSERT_EQ(1u, skipped.size());
  auto reason_it = skipped[0].details.find("reason");
  ASSERT_NE(reason_it, skipped[0].details.end());
  EXPECT_EQ("page_popup_open", reason_it->second);
}
#endif  // !BUILDFLAG(IS_ANDROID)

class ActorTypeToolKeyboardSelectAllAllEditableBrowserTest
    : public ActorTypeToolBrowserTest {
 public:
  ActorTypeToolKeyboardSelectAllAllEditableBrowserTest() {
    feature_list_.InitAndEnableFeatureWithParameters(
        kActorTypeToolKeyboardSelectAll,
        {{kActorTypeToolKeyboardSelectAllScope.name, "all_editable"}});
  }
  ~ActorTypeToolKeyboardSelectAllAllEditableBrowserTest() override = default;

 protected:
  void TypeAtNode(const std::string& selector, std::string_view text) {
    std::optional<int> id = GetDOMNodeId(*main_frame(), selector);
    ASSERT_TRUE(id) << selector;
    std::unique_ptr<ToolRequest> action =
        MakeTypeRequest(*main_frame(), *id, text, /*follow_by_enter=*/false);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// 13a. scope=all_editable sends the chord to directly-clicked native editables.
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllAllEditableBrowserTest,
                       SendsChordToDirectEditables) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/type_virtual_editor.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#direct-input", "in"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.directChords['direct-input']"));
  EXPECT_EQ("in", EvalJs(web_contents(),
                         "document.getElementById('direct-input').value"));

  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#direct-textarea", "ta"));
  EXPECT_EQ(1,
            EvalJs(web_contents(), "window.directChords['direct-textarea']"));
  EXPECT_EQ("ta", EvalJs(web_contents(),
                         "document.getElementById('direct-textarea').value"));

  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#direct-ce", "ce"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.directChords['direct-ce']"));
  EXPECT_EQ("ce", EvalJs(web_contents(),
                         "document.getElementById('direct-ce').textContent"));
}

// 13b. scope=all_editable still skips readonly, <input readonly
// role="textbox">, and non-editable #focusableDiv.
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllAllEditableBrowserTest,
                       SkipsReadonlyAndNonEditable) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/type_virtual_editor.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#readonly-input", "z"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.directChords['readonly-input']"));
  EXPECT_EQ("keep", EvalJs(web_contents(),
                           "document.getElementById('readonly-input').value"));

  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#readonly-role-textbox", "z"));
  EXPECT_EQ(0, EvalJs(web_contents(),
                      "window.directChords['readonly-role-textbox']"));
  EXPECT_EQ("keep",
            EvalJs(web_contents(),
                   "document.getElementById('readonly-role-textbox').value"));

  const GURL non_input_url = embedded_https_test_server().GetURL(
      "example.com", "/actor/type_non_input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), non_input_url));
  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#focusableDiv", "xy"));
  EXPECT_EQ(
      "keydown[x],keypress[x],keyup[x],"
      "keydown[y],keypress[y],keyup[y]",
      EvalJs(web_contents(), "input_event_log.join(',')"));
}

// 13c. scope=all_editable still skips <canvas> and ARIA grid/gridcell surfaces.
IN_PROC_BROWSER_TEST_F(ActorTypeToolKeyboardSelectAllAllEditableBrowserTest,
                       SkipsExcludedSurfaces) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/type_virtual_editor.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#canvas-wrapper", "z"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.canvasState.chordCount"));
  EXPECT_EQ("A1,B1", EvalJs(web_contents(), "window.canvasState.cells"));

  ASSERT_NO_FATAL_FAILURE(TypeAtNode("#grid-cell", "z"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.gridState.chordCount"));
  EXPECT_EQ("A1,B1", EvalJs(web_contents(), "window.gridState.cells"));
}

class ActorTypeToolKeyboardSelectAllIncrementalTypingBrowserTest
    : public ActorTypeToolBrowserTest {
 public:
  ActorTypeToolKeyboardSelectAllIncrementalTypingBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{kActorTypeToolKeyboardSelectAll, {}},
         {features::kGlicActorIncrementalTyping,
          {{features::kGlicActorIncrementalTypingClearAutoSelection.name,
            "true"}}}},
        {});
  }
  ~ActorTypeToolKeyboardSelectAllIncrementalTypingBrowserTest() override =
      default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// 14. Incremental typing with ClearAutoSelection=true replaces the virtual
// editor cleanly with Backspace kept as the first dispatched key after the
// synchronous Select-All chord.
IN_PROC_BROWSER_TEST_F(
    ActorTypeToolKeyboardSelectAllIncrementalTypingBrowserTest,
    ReplacesVirtualEditorCleanly) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/type_virtual_editor.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> editor_id = GetDOMNodeId(*main_frame(), "#ve-empty");
  ASSERT_TRUE(editor_id);
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*main_frame(), *editor_id, "ok",
                      /*follow_by_enter=*/false);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ("ok", EvalJs(web_contents(), "window.editors.empty.modelText"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.editors.empty.chordCount"));
  EXPECT_EQ("a,Backspace,o,k",
            EvalJs(web_contents(),
                   "window.editors.empty.keyLog.filter(e => e.type === "
                   "'keydown').map(e => e.key).join(',')"));
}

// 14b. Coordinate-targeting a sibling line <span> inside a non-empty hidden
// <textarea> proxy under incremental typing must not trigger
// KeyDispatcher::ShouldRestartOnFocusSwap() to run SelectAll on the proxy.
IN_PROC_BROWSER_TEST_F(
    ActorTypeToolKeyboardSelectAllIncrementalTypingBrowserTest,
    CoordinateTargetDoesNotSelectProxy) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/type_virtual_editor.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  const gfx::Point target = gfx::ToFlooredPoint(
      GetCenterCoordinatesOfElementWithId(web_contents(), "ve-nonempty-line"));
  std::unique_ptr<ToolRequest> action =
      MakeTypeRequest(*active_tab(), target, "ok", /*follow_by_enter=*/false);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ("ok", EvalJs(web_contents(), "window.editors.nonempty.modelText"));
  EXPECT_EQ(1, EvalJs(web_contents(), "window.editors.nonempty.chordCount"));
  EXPECT_EQ(0, EvalJs(web_contents(), "window.editors.nonempty.selectCount"));
  EXPECT_EQ(0,
            EvalJs(web_contents(), "window.editors.nonempty.selectStartCount"));
  EXPECT_EQ(false, EvalJs(web_contents(),
                          "window.editors.nonempty.proxySelectedDuringChord"));
  EXPECT_EQ(false,
            EvalJs(web_contents(),
                   "window.editors.nonempty.proxySelectedBeforeBackspace"));
  EXPECT_EQ("a,Backspace,o,k",
            EvalJs(web_contents(),
                   "window.editors.nonempty.keyLog.filter(e => e.type === "
                   "'keydown').map(e => e.key).join(',')"));
}

}  // namespace
}  // namespace actor
