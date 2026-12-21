// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/feature_list.h"
#include "base/json/json_reader.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/javascript_dialog_interceptor.h"
#include "chrome/browser/actor/tab_observation_strategy.h"
#include "chrome/browser/actor/tools/execute_js_tool_host.h"
#include "chrome/browser/actor/tools/execute_js_tool_request.h"
#include "chrome/browser/actor/tools/sensitive_data_taint.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor/actor_constants.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/javascript_dialogs/tab_modal_dialog_manager.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_commands.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace actor {

namespace {

using ::testing::AllOf;
using ::testing::EndsWith;
using ::testing::Eq;
using ::testing::HasSubstr;
using ::testing::Optional;
using ::testing::Pointee;
using ::testing::StartsWith;

// The longest timeout a script can have. A script that blocks the renderer's
// main thread for that long outlasts the test, so only cancelling it can
// unblock the page in time.
constexpr uint32_t kMaxTimeoutMs =
    static_cast<uint32_t>(kExecuteJsMaxTimeout.InMilliseconds());

// Returns the value the script produced, or nullopt if it failed.
std::optional<std::string> GetResponse(const mojom::ActionResult& result) {
  if (!IsOk(result) || !result.execute_js_response) {
    return std::nullopt;
  }
  return result.execute_js_response->result;
}

std::optional<base::Value> ParseJsonResponse(
    const mojom::ActionResult& result) {
  std::optional<std::string> response = GetResponse(result);
  if (!response) {
    return std::nullopt;
  }
  return base::JSONReader::Read(*response, base::JSON_PARSE_RFC);
}

std::optional<std::string> GetJsErrorMessage(
    const mojom::ActionResult& result) {
  if (!result.execute_js_response) {
    return std::nullopt;
  }
  return result.execute_js_response->js_error_message;
}

void SaveActorConsoleMethods(content::WebContents* web_contents) {
  ASSERT_TRUE(content::ExecJs(web_contents,
                              "window._savedActorConsole = {"
                              "  log: console.log,"
                              "  info: console.info,"
                              "  warn: console.warn,"
                              "  error: console.error,"
                              "};",
                              content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                              ISOLATED_WORLD_ID_ACTOR));
}

bool AreActorConsoleMethodsRestored(content::WebContents* web_contents) {
  return content::EvalJs(web_contents,
                         "console.log === window._savedActorConsole.log &&"
                         "console.info === window._savedActorConsole.info &&"
                         "console.warn === window._savedActorConsole.warn &&"
                         "console.error === window._savedActorConsole.error",
                         content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                         ISOLATED_WORLD_ID_ACTOR)
      .ExtractBool();
}

// Returns the captured console output, or nullopt if there is no response.
std::optional<std::string> GetConsoleLogs(const mojom::ActionResult& result) {
  if (!result.execute_js_response) {
    return std::nullopt;
  }
  return result.execute_js_response->console_logs;
}

}  // namespace

class ActorToolsExecuteJsTest : public ActorToolsTest {
 public:
  ActorToolsExecuteJsTest() {
    features_.InitAndEnableFeature(features::kGlicActor);
  }

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    unmanaged_override_ = std::make_unique<ScopedUnmanagedForTesting>(
        Profile::FromBrowserContext(web_contents()->GetBrowserContext()));
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  void TearDownOnMainThread() override {
    unmanaged_override_.reset();
    ActorToolsTest::TearDownOnMainThread();
  }

  // Page actions on localhost are gated as sensitive (see
  // kGlicActorLocalhostIsSensitive), so act on an HTTPS origin with a
  // non-localhost host name instead.
  GURL GetTestPageUrl(std::string_view path = "/title1.html") {
    return embedded_https_test_server().GetURL("example.com", path);
  }

  // Returns a request to run `script_code` in the current document of `frame`,
  // or of the main frame if `frame` is null.
  std::unique_ptr<ToolRequest> MakeRequest(
      const std::string& script_code,
      uint32_t timeout_ms = 5000,
      content::RenderFrameHost* frame = nullptr) {
    auto document_id =
        optimization_guide::DocumentIdentifierUserData::
            GetOrCreateForCurrentDocument(frame ? frame : main_frame())
                ->token();
    return std::make_unique<ExecuteJsToolRequest>(
        ActorSurfaceHandle::From(active_tab()->GetHandle()), document_id,
        script_code, timeout_ms);
  }

  // Returns a request to run `script_code` in the current document of the main
  // frame of `tab`, which needn't be the active tab.
  std::unique_ptr<ToolRequest> MakeRequestForTab(
      tabs::TabInterface& tab,
      const std::string& script_code) {
    base::UnguessableToken document_id =
        optimization_guide::DocumentIdentifierUserData::
            GetOrCreateForCurrentDocument(
                tab.GetContents()->GetPrimaryMainFrame())
                ->token();
    return std::make_unique<ExecuteJsToolRequest>(
        ActorSurfaceHandle::From(tab.GetHandle()), document_id, script_code);
  }

  // Runs `request` and returns its result, or null if there isn't exactly one.
  mojom::ActionResultPtr Run(std::unique_ptr<ToolRequest> request) {
    auto action_result = RunWithLatencyInfo(std::move(request));
    return action_result
               ? std::move(
                     action_result->tool_result.deprecated_action_result())
               : nullptr;
  }

  std::optional<ToolResultWithLatencyInfo> RunWithLatencyInfo(
      std::unique_ptr<ToolRequest> request) {
    ActResultFuture result;
    actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
    const auto& action_results = result.Get();
    if (action_results.size() != 1u ||
        !action_results[0].tool_result.deprecated_action_result()) {
      ADD_FAILURE() << "Expected exactly one action result, got "
                    << action_results.size();
      return std::nullopt;
    }
    return action_results[0];
  }

  mojom::ActionResultPtr RunExecuteJsTool(const std::string& script_code,
                                          uint32_t timeout_ms = 5000) {
    return Run(MakeRequest(script_code, timeout_ms));
  }

  std::optional<ToolResultWithLatencyInfo> RunExecuteJsToolWithLatencyInfo(
      const std::string& script_code,
      uint32_t timeout_ms = 5000) {
    return RunWithLatencyInfo(MakeRequest(script_code, timeout_ms));
  }

  // Verifies `dict["center_0_999"]` against the viewport dimensions captured
  // in `window.__capturedViewport` inside `ISOLATED_WORLD_ID_ACTOR` during
  // `RunExecuteJsTool`, avoiding cross-IPC viewport resize races.
  void ExpectCenterMatchesCapturedViewport(const base::DictValue& dict) {
    const base::DictValue* center = dict.FindDict("center_0_999");
    ASSERT_TRUE(center);
    int expected_x =
        content::EvalJs(web_contents(),
                        "Math.round((window.__capturedViewport.cx / "
                        "window.__capturedViewport.w) * 999)",
                        content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                        ISOLATED_WORLD_ID_ACTOR)
            .ExtractInt();
    int expected_y =
        content::EvalJs(web_contents(),
                        "Math.round((window.__capturedViewport.cy / "
                        "window.__capturedViewport.h) * 999)",
                        content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                        ISOLATED_WORLD_ID_ACTOR)
            .ExtractInt();
    EXPECT_EQ(center->FindInt("x"), expected_x);
    EXPECT_EQ(center->FindInt("y"), expected_y);
  }

 private:
  base::test::ScopedFeatureList features_;
  std::unique_ptr<ScopedUnmanagedForTesting> unmanaged_override_;
};

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, SimpleReturn) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto result = RunExecuteJsTool("2 + 2");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*result), "4");
  EXPECT_FALSE(result->execute_js_response->truncated);
  EXPECT_EQ(GetConsoleLogs(*result), "");
}

// Scripts can change the page, so they don't opt out of observations, whether
// they succeed or fail.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, ObservationsRequested) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  for (const char* script : {"2 + 2", "throw new Error('failure')"}) {
    SCOPED_TRACE(script);
    ActResultFuture result;
    actor_task().Act(ToRequestList(MakeRequest(script)), result.GetCallback());
    ASSERT_TRUE(result.Wait());
    EXPECT_EQ(result.GetStrategy().GetScreenshotPolicy(surface),
              ScreenshotPolicy::kRequested);
    EXPECT_EQ(result.GetStrategy().GetPageContentExtractionPolicy(surface),
              PageContentExtractionPolicy::kRequested);
  }
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, ClickButton) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  ASSERT_TRUE(
      content::ExecJs(web_contents(),
                      "const btn = document.createElement('button');"
                      "btn.id = 'test-button';"
                      "btn.textContent = 'Not Clicked';"
                      "btn.onclick = (e) => { btn.textContent = 'Clicked'; };"
                      "document.body.appendChild(btn);"));

  auto result =
      RunExecuteJsTool("document.getElementById('test-button').click();");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);

  // Expect the button text is changed by calling click().
  EXPECT_EQ(
      "Clicked",
      content::EvalJs(web_contents(),
                      "document.getElementById('test-button').textContent"));
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, ClickButtonNotTrusted) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "const btn = document.createElement('button');"
                              "btn.id = 'test-button';"
                              "btn.textContent = 'Not Clicked';"
                              "btn.onclick = (e) => { if (e.isTrusted) "
                              "{btn.textContent = 'Clicked';} };"
                              "document.body.appendChild(btn);"));

  auto result =
      RunExecuteJsTool("document.getElementById('test-button').click();");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);

  // Expect the button text is not changed by calling click() because
  // e.IsTrusted is false.
  EXPECT_EQ(
      "Not Clicked",
      content::EvalJs(web_contents(),
                      "document.getElementById('test-button').textContent"));
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, IsolatedWorldScope) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto result = RunExecuteJsTool("window.actor_isolated_var = 'isolated';");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);

  // Verify variable is NOT present in main world
  EXPECT_EQ(base::Value(),
            content::EvalJs(web_contents(), "window.actor_isolated_var"));
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, ExceptionHandled) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto result = RunExecuteJsTool("throw new Error('test_error');");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsScriptFailed);
  EXPECT_THAT(result->message, HasSubstr("test_error"));
  EXPECT_THAT(result->message, HasSubstr("line 1"));
  EXPECT_EQ(GetJsErrorMessage(*result), result->message);
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, SyncTypeErrorMessageAndLine) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto result = RunExecuteJsTool("const x = null;\nx.foo;");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsScriptFailed);
  EXPECT_THAT(result->message, HasSubstr("TypeError"));
  EXPECT_THAT(result->message, HasSubstr("line 2"));
  EXPECT_EQ(GetJsErrorMessage(*result), result->message);
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, SyntaxError) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto result = RunExecuteJsTool("2 +");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsScriptFailed);
  EXPECT_THAT(result->message, HasSubstr("SyntaxError"));
  EXPECT_THAT(result->message, HasSubstr("line 1"));
  EXPECT_EQ(GetJsErrorMessage(*result), result->message);
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, BareReturnAutoWrapped) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto result = RunExecuteJsTool("const a = 1;\nreturn a + 2; // trailing");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*result), "3");
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, BareAwaitAutoWrapped) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto expr_result = RunExecuteJsTool(
      "await new Promise(r => setTimeout(() => r('awaited_expr'), 50))");
  ASSERT_TRUE(expr_result);
  EXPECT_EQ(expr_result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*expr_result), "\"awaited_expr\"");

  auto semi_result = RunExecuteJsTool(
      "await new Promise(r => setTimeout(() => r('awaited_semi'), 50));");
  ASSERT_TRUE(semi_result);
  EXPECT_EQ(semi_result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*semi_result), "\"awaited_semi\"");

  auto stmt_result = RunExecuteJsTool(
      "const v = await new Promise(r => setTimeout(() => r('awaited_stmt'), "
      "50));\nreturn v;");
  ASSERT_TRUE(stmt_result);
  EXPECT_EQ(stmt_result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*stmt_result), "\"awaited_stmt\"");
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, BareObjectLiteralAutoWrapped) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto result = RunExecuteJsTool("{ a: 1, b: 2 }");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*result), "{\"a\":1,\"b\":2}");

  auto semi_result = RunExecuteJsTool("{ a: 1, b: 2 };");
  ASSERT_TRUE(semi_result);
  EXPECT_EQ(semi_result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*semi_result), "{\"a\":1,\"b\":2}");
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, BareReturnThrowsReportsError) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto result = RunExecuteJsTool("const x = null;\nreturn x.foo;");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsScriptFailed);
  EXPECT_THAT(GetJsErrorMessage(*result), Optional(HasSubstr("TypeError")));
  EXPECT_EQ(GetJsErrorMessage(*result), result->message);
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest,
                       BareReturnWithInnerSyntaxError) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto result = RunExecuteJsTool("return 1;\nconst x = 1; const x = 2;");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsScriptFailed);
  EXPECT_THAT(result->message, HasSubstr("has already been declared"));
  EXPECT_THAT(result->message, HasSubstr("line 2"));
  EXPECT_EQ(GetJsErrorMessage(*result), result->message);
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, TimeoutTriggered) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto result = RunExecuteJsTool("while(true) {}", /*timeout_ms=*/100);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsTimeout);

  // Subsequent execution in the same frame should execute normally and not time
  // out.
  auto follow_up_result = RunExecuteJsTool("2 + 2");
  ASSERT_TRUE(follow_up_result);
  EXPECT_EQ(follow_up_result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*follow_up_result), "4");
}

// Microtasks queued by the script run before script execution returns, so the
// timeout covers them too.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, TimeoutInMicrotask) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  // The script itself returns a value rather than a promise, so only the
  // microtask can make it time out.
  auto result = RunExecuteJsTool("queueMicrotask(() => { while (true) {} }); 1",
                                 /*timeout_ms=*/100);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsTimeout);

  auto follow_up_result = RunExecuteJsTool("2 + 2");
  ASSERT_TRUE(follow_up_result);
  EXPECT_EQ(GetResponse(*follow_up_result), "4");
}

// Converting the result to JSON runs page JavaScript, so it is bounded by the
// timeout too.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, TimeoutConvertingResult) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto result =
      RunExecuteJsTool("({toJSON() { while (true) {} }})", /*timeout_ms=*/200);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsTimeout);

  auto follow_up_result = RunExecuteJsTool("2 + 2");
  ASSERT_TRUE(follow_up_result);
  EXPECT_EQ(GetResponse(*follow_up_result), "4");
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, TimeoutWaitingForPromise) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto result = RunExecuteJsTool("new Promise(() => {})", /*timeout_ms=*/200);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsTimeout);
  // The renderer reports the timeout before the browser's own timer fires.
  EXPECT_THAT(result->message, HasSubstr("promise"));

  auto follow_up_result = RunExecuteJsTool("2 + 2");
  ASSERT_TRUE(follow_up_result);
  EXPECT_EQ(GetResponse(*follow_up_result), "4");
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, WaitForPromiseFulfilled) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto result = RunExecuteJsTool(
      "new Promise(r => setTimeout(() => r('async_result'), 50))");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*result), "\"async_result\"");
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, WaitForPromiseRejected) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto result = RunExecuteJsTool(
      "new Promise((_, r) => "
      "setTimeout(() => r(new Error('async_fail')), 50))");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsScriptFailed);
  EXPECT_THAT(result->message, HasSubstr("async_fail"));
  EXPECT_EQ(GetJsErrorMessage(*result), result->message);
}

// An exception thrown in an async function rejects the promise it returns, so
// the error is reported.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, AsyncFunctionThrows) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto result =
      RunExecuteJsTool("(async () => { throw new Error('thrown_error'); })()");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsScriptFailed);
  EXPECT_THAT(GetJsErrorMessage(*result), Optional(HasSubstr("thrown_error")));
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, AsyncFunctionWithAwait) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto result = RunExecuteJsTool(
      "(async () => { await new Promise(r => setTimeout(r, 50)); return "
      "'awaited_val'; })()");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*result), "\"awaited_val\"");
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, LongResultTruncated) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto result = RunExecuteJsTool(
      base::StringPrintf("'x'.repeat(%zu)", kExecuteJsMaxResultBytes + 1));
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
  ASSERT_TRUE(result->execute_js_response);
  EXPECT_TRUE(result->execute_js_response->truncated);
  EXPECT_EQ(result->execute_js_response->result.size(),
            kExecuteJsMaxResultBytes);
  EXPECT_THAT(result->execute_js_response->result, StartsWith("\"xxx"));
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, MultipleScriptsInOneAct) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  ActResultFuture result;
  actor_task().Act(ToRequestList(MakeRequest("1"), MakeRequest("'two'")),
                   result.GetCallback());
  const auto& action_results = result.Get();
  ASSERT_EQ(action_results.size(), 2u);
  EXPECT_EQ(
      GetResponse(*action_results[0].tool_result.deprecated_action_result()),
      "1");
  EXPECT_EQ(
      GetResponse(*action_results[1].tool_result.deprecated_action_result()),
      "\"two\"");
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, ScriptNavigatesPage) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  // Keep the script waiting so the navigation starts before it finishes.
  content::TestNavigationObserver navigation_observer(web_contents());
  auto result =
      RunExecuteJsTool("location.href = '/title2.html'; new Promise(() => {})");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsNavigated);

  // The tool in the old document was cancelled, so the frame accepts a new one
  // right away.
  navigation_observer.Wait();
  ASSERT_EQ(web_contents()->GetLastCommittedURL(),
            GetTestPageUrl("/title2.html"));
  auto follow_up_result = RunExecuteJsTool("2 + 2");
  ASSERT_TRUE(follow_up_result);
  EXPECT_EQ(GetResponse(*follow_up_result), "4");
}

// The navigation can only commit once the renderer's main thread is free, so
// the script that blocks it is terminated when the navigation starts.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest,
                       ScriptNavigatesPageThenBlocksMainThread) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  content::TestNavigationObserver navigation_observer(web_contents());
  auto result = RunExecuteJsTool(
      "location.href = '/title2.html'; while (true) {}", kMaxTimeoutMs);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsNavigated);

  navigation_observer.Wait();
  ASSERT_EQ(web_contents()->GetLastCommittedURL(),
            GetTestPageUrl("/title2.html"));
  auto follow_up_result = RunExecuteJsTool("2 + 2");
  ASSERT_TRUE(follow_up_result);
  EXPECT_EQ(GetResponse(*follow_up_result), "4");
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest,
                       StopTaskWhileWaitingForPromise) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  SaveActorConsoleMethods(web_contents());

  // The promise settles only when window.settle() is called in the actor's
  // isolated world.
  content::TitleWatcher title_watcher(web_contents(), u"waiting");
  ActResultFuture result;
  actor_task().Act(ToRequestList(MakeRequest("new Promise(resolve => {"
                                             "  window.settle = resolve;"
                                             "  document.title = 'waiting';"
                                             "})",
                                             /*timeout_ms=*/30000)),
                   result.GetCallback());
  ASSERT_EQ(title_watcher.WaitAndGetTitle(), u"waiting");

  actor_keyed_service().StopTask(task_id_,
                                 ActorTask::StoppedReason::kStoppedByUser);
  ExpectErrorResult(result, mojom::ActionResultCode::kTaskWentAway);

  // Console methods are restored after cancellation and settling the promise
  // after the tool is gone is harmless.
  EXPECT_TRUE(AreActorConsoleMethodsRestored(web_contents()));
  EXPECT_EQ(true, content::EvalJs(web_contents(), "window.settle(1); true",
                                  content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                                  ISOLATED_WORLD_ID_ACTOR));
  EXPECT_EQ(2, content::EvalJs(web_contents(), "1 + 1"));
}

// When the user stops the task, a script that blocks the renderer's main thread
// is terminated, so that the page responds again right away.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, StopTaskWhileScriptRuns) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  // The title change reaches the browser even though the script then blocks
  // the renderer's main thread.
  content::TitleWatcher title_watcher(web_contents(), u"running");
  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeRequest("document.title = 'running'; while (true) {}",
                                kMaxTimeoutMs)),
      result.GetCallback());
  ASSERT_EQ(title_watcher.WaitAndGetTitle(), u"running");

  actor_keyed_service().StopTask(task_id_,
                                 ActorTask::StoppedReason::kStoppedByUser);
  ExpectErrorResult(result, mojom::ActionResultCode::kTaskWentAway);

  EXPECT_EQ(2, content::EvalJs(web_contents(), "1 + 1"));
}

// When the user takes over the task, a script that blocks the renderer's main
// thread is terminated, so that the user can use the page. Scripts run normally
// once the task resumes.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, PauseTaskWhileScriptRuns) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  content::TitleWatcher title_watcher(web_contents(), u"running");
  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeRequest("document.title = 'running'; while (true) {}",
                                kMaxTimeoutMs)),
      result.GetCallback());
  ASSERT_EQ(title_watcher.WaitAndGetTitle(), u"running");

  actor_task().Pause(/*from_actor=*/false);
  ExpectErrorResult(result, mojom::ActionResultCode::kTaskPaused);
  EXPECT_EQ(2, content::EvalJs(web_contents(), "1 + 1"));

  actor_task().Resume();
  auto follow_up_result = RunExecuteJsTool("2 + 2");
  ASSERT_TRUE(follow_up_result);
  EXPECT_EQ(GetResponse(*follow_up_result), "4");
}

// Converting the result runs page JavaScript, which stopping the task
// terminates too.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, StopTaskWhileConvertingResult) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  content::TitleWatcher title_watcher(web_contents(), u"converting");
  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeRequest(
          "({toJSON() { document.title = 'converting'; while (true) {} }})",
          kMaxTimeoutMs)),
      result.GetCallback());
  ASSERT_EQ(title_watcher.WaitAndGetTitle(), u"converting");

  actor_keyed_service().StopTask(task_id_,
                                 ActorTask::StoppedReason::kStoppedByUser);
  ExpectErrorResult(result, mojom::ActionResultCode::kTaskWentAway);

  EXPECT_EQ(2, content::EvalJs(web_contents(), "1 + 1"));
}

// So does converting the value of the promise that the script returned, once
// the promise is fulfilled.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest,
                       StopTaskWhileConvertingPromiseResult) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  // The promise is fulfilled in a page task, while the tool waits for it.
  content::TitleWatcher title_watcher(web_contents(), u"converting");
  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeRequest(
          "new Promise(resolve => {"
          "  const channel = new MessageChannel();"
          "  channel.port1.onmessage = () => resolve({"
          "    toJSON() { document.title = 'converting'; while (true) {} }"
          "  });"
          "  channel.port2.postMessage(null);"
          "})",
          kMaxTimeoutMs)),
      result.GetCallback());
  ASSERT_EQ(title_watcher.WaitAndGetTitle(), u"converting");

  actor_keyed_service().StopTask(task_id_,
                                 ActorTask::StoppedReason::kStoppedByUser);
  ExpectErrorResult(result, mojom::ActionResultCode::kTaskWentAway);

  EXPECT_EQ(2, content::EvalJs(web_contents(), "1 + 1"));
}

// And describing the reason that the promise is rejected with.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest,
                       StopTaskWhileDescribingPromiseRejection) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  // The promise is rejected in a page task, while the tool waits for it.
  content::TitleWatcher title_watcher(web_contents(), u"describing");
  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeRequest(
          "new Promise((resolve, reject) => {"
          "  const channel = new MessageChannel();"
          "  channel.port1.onmessage = () => reject({"
          "    toString() { document.title = 'describing'; while (true) {} }"
          "  });"
          "  channel.port2.postMessage(null);"
          "})",
          kMaxTimeoutMs)),
      result.GetCallback());
  ASSERT_EQ(title_watcher.WaitAndGetTitle(), u"describing");

  actor_keyed_service().StopTask(task_id_,
                                 ActorTask::StoppedReason::kStoppedByUser);
  ExpectErrorResult(result, mojom::ActionResultCode::kTaskWentAway);

  EXPECT_EQ(2, content::EvalJs(web_contents(), "1 + 1"));
}

// Formatting the arguments of `console.*` calls in callbacks that the script
// scheduled runs page JavaScript too, e.g. getters, which stopping the task
// terminates.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest,
                       StopTaskWhileFormattingConsoleArgInCallback) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  SaveActorConsoleMethods(web_contents());

  // The callback runs as a page task while the tool waits for the promise.
  content::TitleWatcher title_watcher(web_contents(), u"formatting");
  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeRequest(
          "new Promise(() => {"
          "  const channel = new MessageChannel();"
          "  channel.port1.onmessage = () => console.log({"
          "    get hang() { document.title = 'formatting'; while (true) {} }"
          "  });"
          "  channel.port2.postMessage(null);"
          "})",
          kMaxTimeoutMs)),
      result.GetCallback());
  ASSERT_EQ(title_watcher.WaitAndGetTitle(), u"formatting");

  actor_keyed_service().StopTask(task_id_,
                                 ActorTask::StoppedReason::kStoppedByUser);
  ExpectErrorResult(result, mojom::ActionResultCode::kTaskWentAway);

  EXPECT_EQ(2, content::EvalJs(web_contents(), "1 + 1"));
  EXPECT_TRUE(AreActorConsoleMethodsRestored(web_contents()));
}

// These tests rely on how desktop windows open, move and close tabs.
#if !BUILDFLAG(IS_ANDROID)
// Moving the tab to another window fails the tool, and terminates its script,
// which would otherwise keep blocking the page until the script times out.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest,
                       MoveTabToNewWindowWhileScriptRuns) {
  // Open the page in a second tab, so that the window stays open once the tab
  // moves out of it.
  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(GetTestPageUrl()));
  content::WebContents* contents = web_contents();

  content::TitleWatcher title_watcher(contents, u"running");
  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeRequest("document.title = 'running'; while (true) {}",
                                kMaxTimeoutMs)),
      result.GetCallback());
  ASSERT_EQ(title_watcher.WaitAndGetTitle(), u"running");

  chrome::MoveActiveTabToNewWindow(active_tab()->GetBrowserWindowInterface());
  ExpectErrorResult(result, mojom::ActionResultCode::kTabWentAway);

  EXPECT_EQ(2, content::EvalJs(contents, "1 + 1"));
}

// Closing the tab terminates its script, which would otherwise keep blocking
// the pages that share its renderer process until the script times out.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, CloseTabWhileScriptRuns) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  content::WebContents* opener = web_contents();

  // A same-site page that the page opens shares its renderer process.
  content::WebContents* popup = nullptr;
  {
    // Only observe the popup: acting on it creates the actor overlay's
    // `WebContents` too.
    content::WebContentsAddedObserver popup_observer;
    ASSERT_TRUE(content::ExecJs(opener, "window.open('/title2.html')"));
    popup = popup_observer.GetWebContents();
  }
  ASSERT_TRUE(content::WaitForLoadStop(popup));
  ASSERT_EQ(web_contents(), popup);
  ASSERT_EQ(popup->GetPrimaryMainFrame()->GetProcess(),
            opener->GetPrimaryMainFrame()->GetProcess());

  content::TitleWatcher title_watcher(popup, u"running");
  ActResultFuture result;
  actor_task().Act(
      ToRequestList(MakeRequest("document.title = 'running'; while (true) {}",
                                kMaxTimeoutMs)),
      result.GetCallback());
  ASSERT_EQ(title_watcher.WaitAndGetTitle(), u"running");

  active_tab()->Close();
  ExpectErrorResult(result, mojom::ActionResultCode::kTaskWentAway);

  EXPECT_EQ(2, content::EvalJs(opener, "1 + 1"));
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, SubframeDocumentRejected) {
  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GetTestPageUrl("/iframe.html")));
  content::RenderFrameHost* child_frame =
      content::ChildFrameAt(main_frame(), 0);
  ASSERT_TRUE(child_frame);

  auto result = Run(MakeRequest("2 + 2", /*timeout_ms=*/5000, child_frame));
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code,
            mojom::ActionResultCode::kExecuteJsTargetNotMainFrame);
}

// Scripts don't run at all in a document that an actor tool filled sensitive
// data into.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, TaintedDocumentBlocksScript) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  TaintDocument(*main_frame());

  mojom::ActionResultPtr result = RunExecuteJsTool("window.scriptRan = true;");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsDocumentTainted);
  EXPECT_EQ(false, content::EvalJs(web_contents(), "!!window.scriptRan",
                                   content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                                   ISOLATED_WORLD_ID_ACTOR));
}

// Even if `TimeOfUseValidation()` passed before a taint occurred, `Invoke()`
// re-checks and refuses to run the script.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest,
                       TaintedAfterTimeOfUseValidationBlocksInvoke) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  base::UnguessableToken document_id =
      optimization_guide::DocumentIdentifierUserData::
          GetOrCreateForCurrentDocument(main_frame())
              ->token();
  ExecuteJsToolHost host(actor_task().id(), actor_task().GetExecutionEngine(),
                         ActorSurfaceHandle::From(active_tab()->GetHandle()),
                         document_id, "window.scriptRan = true;",
                         /*timeout_ms=*/5000);
  mojom::ActionResultPtr validation_result =
      host.TimeOfUseValidation(/*last_observation=*/nullptr);
  ASSERT_TRUE(validation_result);
  ASSERT_EQ(validation_result->code, mojom::ActionResultCode::kOk);

  TaintDocument(*main_frame());

  base::test::TestFuture<mojom::ActionResultPtr> invoke_result;
  host.Invoke(invoke_result.GetCallback());
  ASSERT_TRUE(invoke_result.Get());
  EXPECT_EQ(invoke_result.Get()->code,
            mojom::ActionResultCode::kExecuteJsDocumentTainted);
  EXPECT_EQ(false, content::EvalJs(web_contents(), "!!window.scriptRan",
                                   content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                                   ISOLATED_WORLD_ID_ACTOR));
}

// If a reachable document becomes tainted while an async script is pending,
// `ExecuteJsToolHost` actively cancels the script in the renderer and returns
// `kExecuteJsDocumentTainted` without waiting for the promise to resolve.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest,
                       TaintedWhileAsyncScriptRunningCancelsScript) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  SaveActorConsoleMethods(web_contents());
  base::UnguessableToken document_id =
      optimization_guide::DocumentIdentifierUserData::
          GetOrCreateForCurrentDocument(main_frame())
              ->token();
  ExecuteJsToolHost host(actor_task().id(), actor_task().GetExecutionEngine(),
                         ActorSurfaceHandle::From(active_tab()->GetHandle()),
                         document_id,
                         "document.title = 'running'; new Promise(() => {})",
                         /*timeout_ms=*/kMaxTimeoutMs);
  mojom::ActionResultPtr validation_result =
      host.TimeOfUseValidation(/*last_observation=*/nullptr);
  ASSERT_TRUE(validation_result);
  ASSERT_EQ(validation_result->code, mojom::ActionResultCode::kOk);

  content::TitleWatcher title_watcher(web_contents(), u"running");
  base::test::TestFuture<mojom::ActionResultPtr> invoke_result;
  host.Invoke(invoke_result.GetCallback());
  ASSERT_EQ(title_watcher.WaitAndGetTitle(), u"running");

  TaintDocument(*main_frame());

  ASSERT_TRUE(invoke_result.Get());
  EXPECT_EQ(invoke_result.Get()->code,
            mojom::ActionResultCode::kExecuteJsDocumentTainted);
  EXPECT_TRUE(AreActorConsoleMethodsRestored(web_contents()));
  EXPECT_EQ(2, content::EvalJs(web_contents(), "1 + 1"));
}

// The taint lasts as long as the document: same-document navigations keep it,
// while cross-document navigations clear it.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest,
                       TaintLastsUntilCrossDocumentNavigation) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  TaintDocument(*main_frame());

  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "history.pushState({}, '', 'pushed.html');"));
  mojom::ActionResultPtr same_document_result = RunExecuteJsTool("2 + 2");
  ASSERT_TRUE(same_document_result);
  EXPECT_EQ(same_document_result->code,
            mojom::ActionResultCode::kExecuteJsDocumentTainted);

  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GetTestPageUrl("/title2.html")));
  mojom::ActionResultPtr cross_document_result = RunExecuteJsTool("2 + 2");
  ASSERT_TRUE(cross_document_result);
  EXPECT_EQ(GetResponse(*cross_document_result), "4");
}

// Scripts can reach frames throughout their page, so a tainted subframe blocks
// them until it navigates to another document.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, TaintedSubframeBlocksScript) {
  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GetTestPageUrl("/iframe.html")));
  content::RenderFrameHost* child_frame =
      content::ChildFrameAt(main_frame(), 0);
  ASSERT_TRUE(child_frame);
  TaintDocument(*child_frame);

  mojom::ActionResultPtr blocked_result = RunExecuteJsTool("2 + 2");
  ASSERT_TRUE(blocked_result);
  EXPECT_EQ(blocked_result->code,
            mojom::ActionResultCode::kExecuteJsDocumentTainted);

  ASSERT_TRUE(content::NavigateIframeToURL(web_contents(), "test",
                                           GetTestPageUrl("/title2.html")));
  mojom::ActionResultPtr result = RunExecuteJsTool("2 + 2");
  ASSERT_TRUE(result);
  EXPECT_EQ(GetResponse(*result), "4");
}

// Scripts can reach same-origin windows of their browsing context group, so a
// tainted popup blocks them in its opener.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest,
                       TaintedPopupBlocksScriptInOpener) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  tabs::TabInterface* opener_tab = active_tab();

  content::WebContentsAddedObserver popup_observer;
  ASSERT_TRUE(content::ExecJs(
      web_contents(), content::JsReplace("void window.open($1);",
                                         GetTestPageUrl("/title2.html"))));
  content::WebContents* popup = popup_observer.GetWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(popup));
  ASSERT_TRUE(
      popup->GetPrimaryMainFrame()->GetSiteInstance()->IsRelatedSiteInstance(
          opener_tab->GetContents()->GetPrimaryMainFrame()->GetSiteInstance()));
  TaintDocument(*popup->GetPrimaryMainFrame());

  mojom::ActionResultPtr blocked_result =
      Run(MakeRequestForTab(*opener_tab, "2 + 2"));
  ASSERT_TRUE(blocked_result);
  EXPECT_EQ(blocked_result->code,
            mojom::ActionResultCode::kExecuteJsDocumentTainted);

  ASSERT_TRUE(content::NavigateToURL(popup, GetTestPageUrl("/title3.html")));
  mojom::ActionResultPtr result = Run(MakeRequestForTab(*opener_tab, "2 + 2"));
  ASSERT_TRUE(result);
  EXPECT_EQ(GetResponse(*result), "4");
}

// Windows in different browsing context groups can't script each other, so a
// tainted document in an unrelated tab doesn't block scripts.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest,
                       TaintedUnrelatedTabDoesNotBlockScript) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  tabs::TabInterface* tab = active_tab();

  ASSERT_NO_FATAL_FAILURE(OpenForegroundTab(GetTestPageUrl("/title2.html")));
  ASSERT_NE(active_tab(), tab);
  ASSERT_FALSE(main_frame()->GetSiteInstance()->IsRelatedSiteInstance(
      tab->GetContents()->GetPrimaryMainFrame()->GetSiteInstance()));
  TaintDocument(*main_frame());

  mojom::ActionResultPtr result = Run(MakeRequestForTab(*tab, "2 + 2"));
  ASSERT_TRUE(result);
  EXPECT_EQ(GetResponse(*result), "4");
}

// Pages can't stop the script with their Content Security Policy.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, StrictCsp) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      GetTestPageUrl(
          "/set-header?Content-Security-Policy: script-src 'none'")));

  auto result = RunExecuteJsTool("console.log('under_csp'); 1 + 1");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*result), "2");
  EXPECT_EQ(GetConsoleLogs(*result), "[log] under_csp");

  // Result and console normalization should also succeed under a strict CSP.
  auto body_result =
      RunExecuteJsTool("console.log(document.body); document.body");
  ASSERT_TRUE(body_result);
  ASSERT_EQ(body_result->code, mojom::ActionResultCode::kOk);
  std::optional<base::Value> parsed = ParseJsonResponse(*body_result);
  ASSERT_TRUE(parsed && parsed->is_dict());
  EXPECT_THAT(parsed->GetDict().FindString("tag"), Pointee(Eq("body")));
  std::optional<std::string> body_logs = GetConsoleLogs(*body_result);
  ASSERT_TRUE(body_logs.has_value());
  ASSERT_THAT(*body_logs, StartsWith("[log] "));
  std::optional<base::Value> parsed_log = base::JSONReader::Read(
      std::string_view(*body_logs).substr(6), base::JSON_PARSE_RFC);
  ASSERT_TRUE(parsed_log && parsed_log->is_dict());
  EXPECT_THAT(parsed_log->GetDict().FindString("tag"), Pointee(Eq("body")));
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, SerializeElement) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "document.body.innerHTML = `"
      "  <a id='nav-link' role='menuitem' aria-label='Go to docs'"
      "     href='/docs' style='display:inline-block;width:100px;height:40px;'>"
      "    Open   Docs"
      "  </a>"
      "  <input id='search-box' aria-label='Search' value='hello world'>"
      "  <input id='secret-box' type='password' value='s3cr3t'>"
      "  <input id='bare-checkbox' type='checkbox'>"
      "  <input id='valued-checkbox' type='checkbox' value='opt1'>"
      "  <button id='icon-btn' aria-label='Close'"
      "          style='width:24px;height:24px;'>"
      "    <svg><style>.st0{fill:#fff;}</style><path/></svg>"
      "  </button>"
      "  <svg width='20' height='20'>"
      "    <a id='svg-link' href='/svg-target'>"
      "      <rect width='20' height='20'/>"
      "    </a>"
      "  </svg>"
      "  <sp-menu-item id='custom-item' role='menuitem'>Settings</sp-menu-item>"
      "  <div id='hidden-el' style='display:none'>Hidden Text</div>"
      "  <form id='clobbered-form' role='form' aria-label='Edit Form'>"
      "    <input type='hidden' name='id' value='42'>"
      "    <input name='tagName'>"
      "    <input name='role'>"
      "    <input name='ariaLabel'>"
      "    <input name='getAttribute'>"
      "    <input name='getBoundingClientRect'>"
      "  </form>"
      "  <div id='shadow-host'></div>"
      "`;"
      "const shadow = document.getElementById('shadow-host')"
      "    .attachShadow({mode: 'open'});"
      "shadow.innerHTML = "
      "    '<button id=\"shadow-btn\">Inside Shadow</button>';"));

  // Link element with metadata and 0-999 center coordinates.
  {
    auto result = RunExecuteJsTool(
        "(() => {"
        "  const el = document.getElementById('nav-link');"
        "  const r = el.getBoundingClientRect();"
        "  window.__capturedViewport = {"
        "    cx: r.left + r.width / 2,"
        "    cy: r.top + r.height / 2,"
        "    w: window.innerWidth,"
        "    h: window.innerHeight,"
        "  };"
        "  return el;"
        "})()");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<base::Value> parsed = ParseJsonResponse(*result);
    ASSERT_TRUE(parsed && parsed->is_dict());
    const base::DictValue& dict = parsed->GetDict();
    EXPECT_THAT(dict.FindString("tag"), Pointee(Eq("a")));
    EXPECT_THAT(dict.FindString("id"), Pointee(Eq("nav-link")));
    EXPECT_THAT(dict.FindString("role"), Pointee(Eq("menuitem")));
    EXPECT_THAT(dict.FindString("ariaLabel"), Pointee(Eq("Go to docs")));
    EXPECT_THAT(dict.FindString("text"), Pointee(Eq("Open Docs")));
    EXPECT_THAT(dict.FindString("href"),
                Pointee(Eq(GetTestPageUrl("/docs").spec())));
    EXPECT_EQ(dict.Find("value"), nullptr);

    ExpectCenterMatchesCapturedViewport(dict);
  }

  // Input element includes its value; password and bare checkbox inputs omit
  // value, while checkboxes with an explicit value attribute keep it.
  {
    auto result = RunExecuteJsTool("document.getElementById('search-box')");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<base::Value> parsed = ParseJsonResponse(*result);
    ASSERT_TRUE(parsed && parsed->is_dict());
    const base::DictValue& dict = parsed->GetDict();
    EXPECT_THAT(dict.FindString("tag"), Pointee(Eq("input")));
    EXPECT_THAT(dict.FindString("id"), Pointee(Eq("search-box")));
    EXPECT_THAT(dict.FindString("ariaLabel"), Pointee(Eq("Search")));
    EXPECT_THAT(dict.FindString("value"), Pointee(Eq("hello world")));
    EXPECT_TRUE(dict.FindDict("center_0_999"));
  }
  {
    auto result = RunExecuteJsTool("document.getElementById('secret-box')");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<base::Value> parsed = ParseJsonResponse(*result);
    ASSERT_TRUE(parsed && parsed->is_dict());
    EXPECT_EQ(parsed->GetDict().Find("value"), nullptr);
  }
  {
    auto result = RunExecuteJsTool("document.getElementById('bare-checkbox')");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<base::Value> parsed = ParseJsonResponse(*result);
    ASSERT_TRUE(parsed && parsed->is_dict());
    EXPECT_EQ(parsed->GetDict().Find("value"), nullptr);
  }
  {
    auto result =
        RunExecuteJsTool("document.getElementById('valued-checkbox')");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<base::Value> parsed = ParseJsonResponse(*result);
    ASSERT_TRUE(parsed && parsed->is_dict());
    EXPECT_THAT(parsed->GetDict().FindString("value"), Pointee(Eq("opt1")));
  }

  // Visible element containing only <svg><style> does not leak CSS into text.
  {
    auto result = RunExecuteJsTool("document.getElementById('icon-btn')");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<base::Value> parsed = ParseJsonResponse(*result);
    ASSERT_TRUE(parsed && parsed->is_dict());
    EXPECT_THAT(parsed->GetDict().FindString("ariaLabel"),
                Pointee(Eq("Close")));
    EXPECT_EQ(parsed->GetDict().Find("text"), nullptr);
  }

  // SVG <a> falls back from SVGAnimatedString .href to the href attribute.
  {
    auto result = RunExecuteJsTool("document.getElementById('svg-link')");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<base::Value> parsed = ParseJsonResponse(*result);
    ASSERT_TRUE(parsed && parsed->is_dict());
    EXPECT_THAT(parsed->GetDict().FindString("href"),
                Pointee(Eq("/svg-target")));
  }

  // Custom element queried via querySelectorAll returns serialized metadata.
  {
    auto result = RunExecuteJsTool("document.querySelectorAll('sp-menu-item')");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<base::Value> parsed = ParseJsonResponse(*result);
    ASSERT_TRUE(parsed && parsed->is_list());
    const base::ListValue& list = parsed->GetList();
    ASSERT_EQ(list.size(), 1u);
    ASSERT_TRUE(list[0].is_dict());
    const base::DictValue& dict = list[0].GetDict();
    EXPECT_THAT(dict.FindString("tag"), Pointee(Eq("sp-menu-item")));
    EXPECT_THAT(dict.FindString("id"), Pointee(Eq("custom-item")));
    EXPECT_THAT(dict.FindString("role"), Pointee(Eq("menuitem")));
    EXPECT_THAT(dict.FindString("text"), Pointee(Eq("Settings")));
    EXPECT_TRUE(dict.FindDict("center_0_999"));
  }

  // Open Shadow DOM element serializes metadata and coordinates.
  {
    auto result = RunExecuteJsTool(
        "document.getElementById('shadow-host').shadowRoot"
        "    .querySelector('button')");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<base::Value> parsed = ParseJsonResponse(*result);
    ASSERT_TRUE(parsed && parsed->is_dict());
    const base::DictValue& dict = parsed->GetDict();
    EXPECT_THAT(dict.FindString("tag"), Pointee(Eq("button")));
    EXPECT_THAT(dict.FindString("id"), Pointee(Eq("shadow-btn")));
    EXPECT_THAT(dict.FindString("text"), Pointee(Eq("Inside Shadow")));
    EXPECT_TRUE(dict.FindDict("center_0_999"));
  }

  // Hidden element omits center_0_999 because it has zero layout size.
  {
    auto result = RunExecuteJsTool("document.getElementById('hidden-el')");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<base::Value> parsed = ParseJsonResponse(*result);
    ASSERT_TRUE(parsed && parsed->is_dict());
    const base::DictValue& dict = parsed->GetDict();
    EXPECT_THAT(dict.FindString("tag"), Pointee(Eq("div")));
    EXPECT_THAT(dict.FindString("id"), Pointee(Eq("hidden-el")));
    EXPECT_THAT(dict.FindString("text"), Pointee(Eq("Hidden Text")));
    EXPECT_EQ(dict.Find("center_0_999"), nullptr);
  }

  // Form with named child controls that clobber DOM properties still
  // serializes its own Element metadata cleanly.
  {
    auto result = RunExecuteJsTool("document.getElementById('clobbered-form')");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<base::Value> parsed = ParseJsonResponse(*result);
    ASSERT_TRUE(parsed && parsed->is_dict());
    const base::DictValue& dict = parsed->GetDict();
    EXPECT_THAT(dict.FindString("tag"), Pointee(Eq("form")));
    EXPECT_THAT(dict.FindString("id"), Pointee(Eq("clobbered-form")));
    EXPECT_THAT(dict.FindString("role"), Pointee(Eq("form")));
    EXPECT_THAT(dict.FindString("ariaLabel"), Pointee(Eq("Edit Form")));
  }

  // XHTML <input> redacts password and default checkbox values even though
  // tagName is lowercase in XML documents.
  {
    auto result = RunExecuteJsTool(
        "(() => {"
        "  const doc = document.implementation.createDocument("
        "      'http://www.w3.org/1999/xhtml', 'html', null);"
        "  const pw = doc.createElement('input');"
        "  pw.type = 'password';"
        "  pw.value = 's3cr3t';"
        "  const cb = doc.createElement('input');"
        "  cb.type = 'checkbox';"
        "  return { pw, cb };"
        "})()");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<base::Value> parsed = ParseJsonResponse(*result);
    ASSERT_TRUE(parsed && parsed->is_dict());
    const base::DictValue* pw = parsed->GetDict().FindDict("pw");
    ASSERT_TRUE(pw);
    EXPECT_THAT(pw->FindString("tag"), Pointee(Eq("input")));
    EXPECT_EQ(pw->Find("value"), nullptr);
    const base::DictValue* cb = parsed->GetDict().FindDict("cb");
    ASSERT_TRUE(cb);
    EXPECT_THAT(cb->FindString("tag"), Pointee(Eq("input")));
    EXPECT_EQ(cb->Find("value"), nullptr);
  }
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest,
                       SerializeNodeListAndHtmlCollection) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "const ul = document.createElement('ul');"
                              "for (let i = 0; i < 120; ++i) {"
                              "  const li = document.createElement('li');"
                              "  li.className = 'row-item';"
                              "  li.textContent = 'Item ' + i;"
                              "  ul.appendChild(li);"
                              "}"
                              "document.body.appendChild(ul);"));

  // NodeList capped at 100 items.
  {
    auto result = RunExecuteJsTool("document.querySelectorAll('li.row-item')");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<base::Value> parsed = ParseJsonResponse(*result);
    ASSERT_TRUE(parsed && parsed->is_list());
    const base::ListValue& list = parsed->GetList();
    ASSERT_EQ(list.size(), 100u);
    ASSERT_TRUE(list[0].is_dict());
    ASSERT_TRUE(list[99].is_dict());
    EXPECT_THAT(list[0].GetDict().FindString("tag"), Pointee(Eq("li")));
    EXPECT_THAT(list[0].GetDict().FindString("text"), Pointee(Eq("Item 0")));
    // HTMLLIElement has numeric .value = 0 by default; should not leak as
    // value.
    EXPECT_EQ(list[0].GetDict().Find("value"), nullptr);
    EXPECT_THAT(list[99].GetDict().FindString("text"), Pointee(Eq("Item 99")));
  }

  // HTMLCollection capped at 100 items.
  {
    auto result =
        RunExecuteJsTool("document.getElementsByClassName('row-item')");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<base::Value> parsed = ParseJsonResponse(*result);
    ASSERT_TRUE(parsed && parsed->is_list());
    EXPECT_EQ(parsed->GetList().size(), 100u);
  }

  // Empty NodeList serializes to [] instead of {}.
  {
    auto result = RunExecuteJsTool("document.querySelectorAll('.nonexistent')");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetResponse(*result), "[]");
  }
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, SerializeErrorMapSetAndNested) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "const btn = document.createElement('button');"
                              "btn.id = 'ok-btn';"
                              "btn.textContent = 'OK';"
                              "document.body.appendChild(btn);"));

  // Error object.
  {
    auto result = RunExecuteJsTool("new TypeError('bad arg')");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<base::Value> parsed = ParseJsonResponse(*result);
    ASSERT_TRUE(parsed && parsed->is_dict());
    EXPECT_THAT(parsed->GetDict().FindString("name"), Pointee(Eq("TypeError")));
    EXPECT_THAT(parsed->GetDict().FindString("message"),
                Pointee(Eq("bad arg")));
  }

  // Top-level BigInt serializes as a lossless JSON string.
  {
    auto result = RunExecuteJsTool("12345678901234567890n");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetResponse(*result), "\"12345678901234567890\"");
  }

  // Nested Map, Set, Element, RegExp, Date, DOMRect, BigInt, boxed primitives,
  // throwing getters, and shared non-circular references.
  {
    auto result = RunExecuteJsTool(
        "(() => {"
        "  const btn = document.getElementById('ok-btn');"
        "  const shared = { k: 7 };"
        "  return {"
        "    map: new Map([['btn', btn], ['count', 2]]),"
        "    set: new Set(['a', btn]),"
        "    err: new Error('warn'),"
        "    re: /foo/gi,"
        "    big: 12345678901234567890n,"
        "    boxed: [new Number(0), new String(''), new Boolean(false), "
        "            Object(99n)],"
        "    date: new Date('2026-11-11T00:00:00.000Z'),"
        "    rect: btn.getBoundingClientRect(),"
        "    pair: [shared, shared],"
        "    get throwing() { throw new Error('getter'); }"
        "  };"
        "})()");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<base::Value> parsed = ParseJsonResponse(*result);
    ASSERT_TRUE(parsed && parsed->is_dict());
    const base::DictValue& dict = parsed->GetDict();

    const base::ListValue* map_list = dict.FindList("map");
    ASSERT_TRUE(map_list);
    ASSERT_EQ(map_list->size(), 2u);
    ASSERT_TRUE((*map_list)[0].is_list() &&
                (*map_list)[0].GetList().size() == 2u);
    ASSERT_TRUE((*map_list)[0].GetList()[1].is_dict());
    EXPECT_THAT((*map_list)[0].GetList()[0].GetIfString(), Pointee(Eq("btn")));
    EXPECT_THAT((*map_list)[0].GetList()[1].GetDict().FindString("id"),
                Pointee(Eq("ok-btn")));
    ASSERT_TRUE((*map_list)[1].is_list() &&
                (*map_list)[1].GetList().size() == 2u);
    EXPECT_THAT((*map_list)[1].GetList()[0].GetIfString(),
                Pointee(Eq("count")));
    EXPECT_EQ((*map_list)[1].GetList()[1].GetIfInt(), 2);

    const base::ListValue* set_list = dict.FindList("set");
    ASSERT_TRUE(set_list);
    ASSERT_EQ(set_list->size(), 2u);
    ASSERT_TRUE((*set_list)[1].is_dict());
    EXPECT_THAT((*set_list)[0].GetIfString(), Pointee(Eq("a")));
    EXPECT_THAT((*set_list)[1].GetDict().FindString("id"),
                Pointee(Eq("ok-btn")));

    const base::DictValue* err = dict.FindDict("err");
    ASSERT_TRUE(err);
    EXPECT_THAT(err->FindString("name"), Pointee(Eq("Error")));
    EXPECT_THAT(err->FindString("message"), Pointee(Eq("warn")));

    EXPECT_THAT(dict.FindString("re"), Pointee(Eq("/foo/gi")));
    EXPECT_THAT(dict.FindString("big"), Pointee(Eq("12345678901234567890")));
    const base::ListValue* boxed = dict.FindList("boxed");
    ASSERT_TRUE(boxed);
    ASSERT_EQ(boxed->size(), 4u);
    EXPECT_EQ((*boxed)[0].GetIfInt(), 0);
    EXPECT_THAT((*boxed)[1].GetIfString(), Pointee(Eq("")));
    EXPECT_EQ((*boxed)[2].GetIfBool(), false);
    EXPECT_THAT((*boxed)[3].GetIfString(), Pointee(Eq("99")));
    EXPECT_THAT(dict.FindString("date"),
                Pointee(Eq("2026-11-11T00:00:00.000Z")));
    const base::DictValue* rect = dict.FindDict("rect");
    ASSERT_TRUE(rect);
    EXPECT_TRUE(rect->FindDouble("width").has_value());

    const base::ListValue* pair = dict.FindList("pair");
    ASSERT_TRUE(pair);
    ASSERT_EQ(pair->size(), 2u);
    ASSERT_TRUE((*pair)[0].is_dict() && (*pair)[1].is_dict());
    EXPECT_EQ((*pair)[0].GetDict().FindInt("k"), 7);
    EXPECT_EQ((*pair)[1].GetDict().FindInt("k"), 7);

    EXPECT_THAT(dict.FindString("throwing"), Pointee(Eq("[Unserializable]")));
  }

  // Circular reference is handled cleanly instead of failing JSON.stringify.
  {
    auto result = RunExecuteJsTool(
        "(() => { const a = {x: 1}; a.self = a; return a; })()");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<base::Value> parsed = ParseJsonResponse(*result);
    ASSERT_TRUE(parsed && parsed->is_dict());
    EXPECT_EQ(parsed->GetDict().FindInt("x"), 1);
    EXPECT_THAT(parsed->GetDict().FindString("self"),
                Pointee(Eq("[Circular]")));
  }

  // Spoofed prototypes, Proxies, overridden array methods, throwing array
  // element getters, and huge sparse arrays do not abort normalization.
  {
    auto result = RunExecuteJsTool(
        "(() => {"
        "  const btn = document.getElementById('ok-btn');"
        "  const badArr = [1, 2];"
        "  Object.defineProperty(badArr, 1, "
        "      { enumerable: true, get() { throw new Error('boom'); } });"
        "  badArr.map = () => { throw new Error('map'); };"
        "  return {"
        "    btn,"
        "    fakeEl: Object.create(Element.prototype),"
        "    protoEl: HTMLElement.prototype,"
        "    protoNl: NodeList.prototype,"
        "    proxyEl: new Proxy(btn, {}),"
        "    spoofRe: { [Symbol.toStringTag]: 'RegExp', a: 1 },"
        "    spoofNl: { [Symbol.toStringTag]: 'NodeList', b: 2 },"
        "    badArr,"
        "    sparse: new Array(100000000)"
        "  };"
        "})()");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<base::Value> parsed = ParseJsonResponse(*result);
    ASSERT_TRUE(parsed && parsed->is_dict());
    const base::DictValue& dict = parsed->GetDict();
    const base::DictValue* btn = dict.FindDict("btn");
    ASSERT_TRUE(btn);
    EXPECT_THAT(btn->FindString("id"), Pointee(Eq("ok-btn")));
    const base::DictValue* spoof_re = dict.FindDict("spoofRe");
    ASSERT_TRUE(spoof_re);
    EXPECT_EQ(spoof_re->FindInt("a"), 1);
    const base::DictValue* spoof_nl = dict.FindDict("spoofNl");
    ASSERT_TRUE(spoof_nl);
    EXPECT_EQ(spoof_nl->FindInt("b"), 2);
    const base::ListValue* bad_arr = dict.FindList("badArr");
    ASSERT_TRUE(bad_arr);
    ASSERT_EQ(bad_arr->size(), 2u);
    EXPECT_EQ((*bad_arr)[0].GetIfInt(), 1);
    EXPECT_THAT((*bad_arr)[1].GetIfString(), Pointee(Eq("[Unserializable]")));
    const base::ListValue* sparse = dict.FindList("sparse");
    ASSERT_TRUE(sparse);
    ASSERT_FALSE(sparse->empty());
    EXPECT_THAT(sparse->back().GetIfString(), Pointee(Eq("[Truncated]")));
  }

  // Infinite loop inside a getter during normalization is bounded by timeout.
  {
    auto result = RunExecuteJsTool("({get hang() { while (true) {} }})",
                                   /*timeout_ms=*/200);
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsTimeout);

    auto follow_up = RunExecuteJsTool("2 + 2");
    ASSERT_TRUE(follow_up);
    EXPECT_EQ(GetResponse(*follow_up), "4");
  }
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, SerializeElementInPromise) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "const btn = document.createElement('button');"
                              "btn.id = 'async-btn';"
                              "btn.textContent = 'Async';"
                              "document.body.appendChild(btn);"));

  auto result = RunExecuteJsTool(
      "new Promise(r => setTimeout(() => "
      "r(document.getElementById('async-btn')), 20))");
  ASSERT_TRUE(result);
  ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
  std::optional<base::Value> parsed = ParseJsonResponse(*result);
  ASSERT_TRUE(parsed && parsed->is_dict());
  EXPECT_THAT(parsed->GetDict().FindString("tag"), Pointee(Eq("button")));
  EXPECT_THAT(parsed->GetDict().FindString("id"), Pointee(Eq("async-btn")));
  EXPECT_THAT(parsed->GetDict().FindString("text"), Pointee(Eq("Async")));
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest,
                       SerializeSameOriginIframeElement) {
  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GetTestPageUrl("/iframe.html")));

  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "const iframe = document.querySelector('iframe');"
      "iframe.style.position = 'fixed';"
      "iframe.style.left = '100px';"
      "iframe.style.top = '80px';"
      "iframe.style.border = '5px solid black';"
      "iframe.style.padding = '10px';"
      "const btn = iframe.contentDocument.createElement('button');"
      "btn.id = 'inner-btn';"
      "btn.style.position = 'fixed';"
      "btn.style.left = '20px';"
      "btn.style.top = '10px';"
      "btn.style.width = '40px';"
      "btn.style.height = '20px';"
      "btn.textContent = 'Inner';"
      "iframe.contentDocument.body.appendChild(btn);"));

  // 100 (iframe left) + 5 (border) + 10 (padding) + 20 (btn left) + 20 (w/2)
  // = 155; 80 + 5 + 10 + 10 + 10 = 115.
  auto result = RunExecuteJsTool(
      "(() => {"
      "  window.__capturedViewport = {"
      "    cx: 155,"
      "    cy: 115,"
      "    w: window.innerWidth,"
      "    h: window.innerHeight,"
      "  };"
      "  return document.querySelector('iframe').contentDocument"
      "      .getElementById('inner-btn');"
      "})()");
  ASSERT_TRUE(result);
  ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
  std::optional<base::Value> parsed = ParseJsonResponse(*result);
  ASSERT_TRUE(parsed && parsed->is_dict());
  const base::DictValue& dict = parsed->GetDict();
  EXPECT_THAT(dict.FindString("tag"), Pointee(Eq("button")));
  EXPECT_THAT(dict.FindString("id"), Pointee(Eq("inner-btn")));
  EXPECT_THAT(dict.FindString("text"), Pointee(Eq("Inner")));

  ExpectCenterMatchesCapturedViewport(dict);
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, ConsoleLogsCaptured) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  // Captures log, info, warn, error (including without a return value).
  {
    auto result = RunExecuteJsTool(
        "const circ = {}; circ.self = circ;"
        "const { log } = console;"
        "console.log('hello', 42, { ok: true });"
        "console.info('step', [1, 2], null, undefined);"
        "console.warn('careful', /abc/i, Symbol('s'));"
        "console.error('boom', new TypeError('bad arg'));"
        "log('destructured', circ);");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetResponse(*result), "");
    std::optional<std::string> logs = GetConsoleLogs(*result);
    ASSERT_TRUE(logs.has_value());
    EXPECT_EQ(*logs,
              "[log] hello 42 {\"ok\":true}\n"
              "[info] step [1,2] null undefined\n"
              "[warn] careful /abc/i Symbol(s)\n"
              "[error] boom TypeError: bad arg\n"
              "[log] destructured {\"self\":\"[Circular]\"}");
  }

  // Subsequent scripts with no console output leave console_logs empty.
  {
    auto result = RunExecuteJsTool("'clean'");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetResponse(*result), "\"clean\"");
    EXPECT_EQ(GetConsoleLogs(*result), "");
  }
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest,
                       ConsoleLogsIsolatedFromMainWorldAndRestored) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  ASSERT_TRUE(
      content::ExecJs(web_contents(),
                      "window._mainOrig = {"
                      "  log: console.log,"
                      "  info: console.info,"
                      "  warn: console.warn,"
                      "  error: console.error,"
                      "};"
                      "window._mainSawOriginalDuringActorScript = false;"
                      "const btn = document.createElement('button');"
                      "btn.id = 'log-btn';"
                      "btn.onclick = () => {"
                      "  window._mainSawOriginalDuringActorScript ="
                      "      console.log === window._mainOrig.log &&"
                      "      console.info === window._mainOrig.info &&"
                      "      console.warn === window._mainOrig.warn &&"
                      "      console.error === window._mainOrig.error;"
                      "  console.log('main_world_only');"
                      "};"
                      "document.body.appendChild(btn);"));

  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "window._actorOrig = {"
                              "  log: console.log,"
                              "  info: console.info,"
                              "  warn: console.warn,"
                              "  error: console.error,"
                              "};",
                              content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                              ISOLATED_WORLD_ID_ACTOR));

  auto result = RunExecuteJsTool(
      "console.log('actor_only');"
      "window._leakedLog = console.log;"
      "document.getElementById('log-btn').click();"
      "({ wrapped: console.log !== window._actorOrig.log })");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*result), "{\"wrapped\":true}");
  EXPECT_EQ(GetConsoleLogs(*result), "[log] actor_only");

  // Main world never observed the wrapper and its logs were not captured.
  EXPECT_EQ(true, content::EvalJs(web_contents(),
                                  "window._mainSawOriginalDuringActorScript"));

  // Original console methods are restored in the isolated world.
  EXPECT_EQ(true, content::EvalJs(web_contents(),
                                  "console.log === window._actorOrig.log &&"
                                  "console.info === window._actorOrig.info &&"
                                  "console.warn === window._actorOrig.warn &&"
                                  "console.error === window._actorOrig.error",
                                  content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                                  ISOLATED_WORLD_ID_ACTOR));

  // Calling a saved wrapper reference after the tool finishes is harmless and
  // does not leak into future invocations.
  ASSERT_TRUE(content::ExecJs(
      web_contents(), "window._leakedLog('after_finish');",
      content::EXECUTE_SCRIPT_DEFAULT_OPTIONS, ISOLATED_WORLD_ID_ACTOR));
  auto follow_up = RunExecuteJsTool("42");
  ASSERT_TRUE(follow_up);
  EXPECT_EQ(follow_up->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetConsoleLogs(*follow_up), "");
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, ConsoleLogsAsyncPromise) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  SaveActorConsoleMethods(web_contents());

  // Fulfilled promise captures sync and async console output.
  {
    auto result = RunExecuteJsTool(
        "console.log('sync_start');"
        "new Promise(resolve => setTimeout(() => {"
        "  console.info('async_done');"
        "  resolve('ok');"
        "}, 50));");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetResponse(*result), "\"ok\"");
    EXPECT_EQ(GetConsoleLogs(*result), "[log] sync_start\n[info] async_done");
    EXPECT_TRUE(AreActorConsoleMethodsRestored(web_contents()));
  }

  // Rejected promise keeps breadcrumbs alongside js_error_message.
  {
    auto result = RunExecuteJsTool(
        "console.log('step_1');"
        "new Promise((_, reject) => setTimeout(() => {"
        "  console.warn('step_2_failed');"
        "  reject(new Error('midway_fail'));"
        "}, 50));");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsScriptFailed);
    EXPECT_THAT(GetJsErrorMessage(*result), Optional(HasSubstr("midway_fail")));
    EXPECT_EQ(GetConsoleLogs(*result), "[log] step_1\n[warn] step_2_failed");
    EXPECT_TRUE(AreActorConsoleMethodsRestored(web_contents()));
  }

  // Timed-out promise keeps breadcrumbs captured before timeout and restores
  // console methods.
  {
    auto result = RunExecuteJsTool(
        "console.log('before_hang');"
        "Promise.resolve().then(() => console.warn('async_breadcrumb'));"
        "new Promise(() => {});",
        /*timeout_ms=*/500);
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsTimeout);
    EXPECT_EQ(GetConsoleLogs(*result),
              "[log] before_hang\n[warn] async_breadcrumb");
    EXPECT_TRUE(AreActorConsoleMethodsRestored(web_contents()));
  }
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest,
                       ConsoleLogsSyncErrorAndTimeout) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  SaveActorConsoleMethods(web_contents());

  // Logs emitted before a synchronous throw are preserved alongside the error.
  {
    auto result = RunExecuteJsTool(
        "console.log('before_throw'); throw new Error('sync_boom');");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsScriptFailed);
    EXPECT_THAT(GetJsErrorMessage(*result), Optional(HasSubstr("sync_boom")));
    EXPECT_EQ(GetConsoleLogs(*result), "[log] before_throw");
    EXPECT_TRUE(AreActorConsoleMethodsRestored(web_contents()));
  }

  // Logs emitted before a synchronous infinite loop timeout are preserved.
  {
    auto result = RunExecuteJsTool("console.log('before_loop'); while(true) {}",
                                   /*timeout_ms=*/500);
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsTimeout);
    EXPECT_EQ(GetConsoleLogs(*result), "[log] before_loop");
    EXPECT_TRUE(AreActorConsoleMethodsRestored(web_contents()));
  }

  // An infinite loop inside toJSON() of a console argument is bounded by the
  // script timeout.
  {
    auto result = RunExecuteJsTool(
        "console.log({ toJSON() { while (true) {} } });", /*timeout_ms=*/500);
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsTimeout);
    EXPECT_EQ(GetConsoleLogs(*result), std::nullopt);
    EXPECT_TRUE(AreActorConsoleMethodsRestored(web_contents()));
  }

  // Logs emitted before a ConvertResult timeout are preserved and console
  // methods are restored.
  {
    auto result = RunExecuteJsTool(
        "console.log('before_convert_timeout');"
        "({ toJSON() { while (true) {} } });",
        /*timeout_ms=*/500);
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsTimeout);
    EXPECT_EQ(GetConsoleLogs(*result), "[log] before_convert_timeout");
    EXPECT_TRUE(AreActorConsoleMethodsRestored(web_contents()));
  }
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, ConsoleLogsLineAndByteCaps) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  // Line cap: only the first kExecuteJsMaxConsoleLines lines are retained.
  {
    auto result = RunExecuteJsTool(base::StringPrintf(
        "for (let i = 0; i < %zu; ++i) console.log('line', i);",
        kExecuteJsMaxConsoleLines + 20));
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<std::string> logs = GetConsoleLogs(*result);
    ASSERT_TRUE(logs.has_value());
    std::vector<std::string> lines = base::SplitString(
        *logs, "\n", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
    EXPECT_EQ(lines.size(), kExecuteJsMaxConsoleLines);
    EXPECT_EQ(lines.front(), "[log] line 0");
    EXPECT_EQ(lines.back(), base::StringPrintf("[log] line %zu",
                                               kExecuteJsMaxConsoleLines - 1));
  }

  // Line cap also bounds embedded newlines in a single console call and stops
  // formatting trailing arguments once the line cap is reached.
  {
    auto result = RunExecuteJsTool(base::StringPrintf(
        "window._trailingArgEvaluated = false;"
        "console.log("
        "  Array.from({length: %zu}, (_, i) => 'n' + i).join('\\n'),"
        "  { get unused() { window._trailingArgEvaluated = true; return 1; } }"
        ");"
        "console.log('dropped');"
        "window._trailingArgEvaluated",
        kExecuteJsMaxConsoleLines + 10));
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetResponse(*result), "false");
    std::optional<std::string> logs = GetConsoleLogs(*result);
    ASSERT_TRUE(logs.has_value());
    std::vector<std::string> lines = base::SplitString(
        *logs, "\n", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
    EXPECT_EQ(lines.size(), kExecuteJsMaxConsoleLines);
    EXPECT_EQ(lines.front(), "[log] n0");
    EXPECT_EQ(lines.back(),
              base::StringPrintf("n%zu", kExecuteJsMaxConsoleLines - 1));
  }

  // Embedded newlines accumulating across multiple arguments in a single
  // console call also obey the line cap and stop evaluating later arguments.
  {
    const size_t first_arg_lines = kExecuteJsMaxConsoleLines - 2;
    auto result = RunExecuteJsTool(base::StringPrintf(
        "window._multiArgTrailingEvaluated = false;"
        "console.log("
        "  Array.from({length: %zu}, (_, i) => 'a' + i).join('\\n'),"
        "  'b0\\nb1\\nb2\\nb3\\nb4',"
        "  { get unused() { window._multiArgTrailingEvaluated = true;"
        "                   return 1; } }"
        ");"
        "console.log('dropped');"
        "window._multiArgTrailingEvaluated",
        first_arg_lines));
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetResponse(*result), "false");
    std::optional<std::string> logs = GetConsoleLogs(*result);
    ASSERT_TRUE(logs.has_value());
    std::vector<std::string> lines = base::SplitString(
        *logs, "\n", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
    EXPECT_EQ(lines.size(), kExecuteJsMaxConsoleLines);
    EXPECT_EQ(lines.front(), "[log] a0");
    EXPECT_EQ(lines[first_arg_lines - 1],
              base::StringPrintf("a%zu b0", first_arg_lines - 1));
    EXPECT_EQ(lines.back(), "b2");
  }

  // Byte cap: ASCII payload truncated to kExecuteJsMaxConsoleBytes.
  {
    auto result = RunExecuteJsTool(base::StringPrintf(
        "console.log('x'.repeat(%zu)); console.log('dropped');",
        kExecuteJsMaxConsoleBytes * 2));
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<std::string> logs = GetConsoleLogs(*result);
    ASSERT_TRUE(logs.has_value());
    EXPECT_EQ(logs->size(), kExecuteJsMaxConsoleBytes);
    EXPECT_THAT(*logs, StartsWith("[log] xxx"));
  }

  // Byte cap with multi-byte UTF-8 preserves valid UTF-8 boundaries.
  {
    auto result = RunExecuteJsTool(base::StringPrintf(
        "console.log('😀'.repeat(%zu));", kExecuteJsMaxConsoleBytes));
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<std::string> logs = GetConsoleLogs(*result);
    ASSERT_TRUE(logs.has_value());
    EXPECT_LE(logs->size(), kExecuteJsMaxConsoleBytes);
    EXPECT_GT(logs->size(), kExecuteJsMaxConsoleBytes - 4);
    EXPECT_TRUE(base::IsStringUTF8(*logs));
  }

  // Zero-byte multi-byte truncation: if the first argument cannot fit even a
  // single code point in the remaining budget, drop the line instead of
  // emitting a bare "[log]" prefix; if a later argument cannot fit, keep the
  // preceding arguments without a trailing space.
  {
    const size_t fill_for_arg0 = kExecuteJsMaxConsoleBytes - 16;
    auto result =
        RunExecuteJsTool(base::StringPrintf("console.log('a'.repeat(%zu));"
                                            "console.log('😀');"
                                            "console.log('after');",
                                            fill_for_arg0));
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetConsoleLogs(*result),
              "[log] " + std::string(fill_for_arg0, 'a'));
  }
  {
    // Leave 3 bytes for the second argument after "[log] ok " and pass a
    // 4-UTF-16-code-unit string so the long-prefix path also truncates to 0
    // bytes cleanly.
    const size_t fill_for_arg1 = kExecuteJsMaxConsoleBytes - 19;
    auto result =
        RunExecuteJsTool(base::StringPrintf("console.log('a'.repeat(%zu));"
                                            "console.log('ok', '😀😀');"
                                            "console.log('after');",
                                            fill_for_arg1));
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetConsoleLogs(*result),
              "[log] " + std::string(fill_for_arg1, 'a') + "\n[log] ok");
  }

  // Lone UTF-16 surrogates are replaced with U+FFFD on both the short
  // WriteUtf8 path and the long-prefix truncation path, and a surrogate pair
  // split at the prefix boundary truncates cleanly without invalid UTF-8.
  {
    auto short_result = RunExecuteJsTool("console.log('a\\uD800b');");
    ASSERT_TRUE(short_result);
    EXPECT_EQ(short_result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetConsoleLogs(*short_result),
              "[log] a\xEF\xBF\xBD"
              "b");

    auto long_leading = RunExecuteJsTool(
        base::StringPrintf("console.log('\\uD800' + 'a'.repeat(%zu));",
                           kExecuteJsMaxConsoleBytes));
    ASSERT_TRUE(long_leading);
    EXPECT_EQ(long_leading->code, mojom::ActionResultCode::kOk);
    std::optional<std::string> leading_logs = GetConsoleLogs(*long_leading);
    ASSERT_TRUE(leading_logs.has_value());
    EXPECT_EQ(leading_logs->size(), kExecuteJsMaxConsoleBytes);
    EXPECT_TRUE(base::IsStringUTF8(*leading_logs));
    EXPECT_THAT(*leading_logs, StartsWith("[log] \xEF\xBF\xBD"
                                          "a"));

    const size_t prefix_a_count = kExecuteJsMaxConsoleBytes - 7;
    auto split_pair = RunExecuteJsTool(base::StringPrintf(
        "console.log('a'.repeat(%zu) + '😀' + 'b'.repeat(10));",
        prefix_a_count));
    ASSERT_TRUE(split_pair);
    EXPECT_EQ(split_pair->code, mojom::ActionResultCode::kOk);
    std::optional<std::string> split_logs = GetConsoleLogs(*split_pair);
    ASSERT_TRUE(split_logs.has_value());
    EXPECT_TRUE(base::IsStringUTF8(*split_logs));
    EXPECT_EQ(*split_logs, "[log] " + std::string(prefix_a_count, 'a'));
  }

  // Huge V8 ConsString ropes truncate cleanly without flattening the whole
  // string, preserving Unicode noncharacters within the byte budget.
  // Temporarily silence the underlying `console.log` in the actor world so
  // forwarding the multi-megabyte rope doesn't exceed the test launcher's stdio
  // output cap.
  {
    auto setup = RunExecuteJsTool(
        "window._origLogDesc = Object.getOwnPropertyDescriptor(console, 'log');"
        "console.log = (...args) => { window._forwardedLen = args[0].length; "
        "};");
    ASSERT_TRUE(setup);
    ASSERT_EQ(setup->code, mojom::ActionResultCode::kOk);

    auto result = RunExecuteJsTool(
        "let s = 'abc\\uFFFF';"
        "for (let i = 0; i < 20; ++i) s += s;"
        "console.log(s);"
        "window._forwardedLen");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetResponse(*result), "4194304");
    std::optional<std::string> logs = GetConsoleLogs(*result);
    ASSERT_TRUE(logs.has_value());
    EXPECT_LE(logs->size(), kExecuteJsMaxConsoleBytes);
    EXPECT_GT(logs->size(), kExecuteJsMaxConsoleBytes - 4);
    EXPECT_TRUE(base::IsStringUTF8AllowingNoncharacters(*logs));
    EXPECT_THAT(*logs, StartsWith("[log] abc\xEF\xBF\xBF"));

    auto teardown = RunExecuteJsTool(
        "if (window._origLogDesc) {"
        "  Object.defineProperty(console, 'log', window._origLogDesc);"
        "} else {"
        "  delete console.log;"
        "}"
        "delete window._origLogDesc;"
        "delete window._forwardedLen;");
    ASSERT_TRUE(teardown);
    EXPECT_EQ(teardown->code, mojom::ActionResultCode::kOk);
  }
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest, ConsoleLogsEdgeCases) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  // Re-entrant console.log, throwing toJSON/toString (with fallback to working
  // toString), 0-arg calls, and constructor guards do not break execution.
  {
    auto result = RunExecuteJsTool(
        "const badFn = () => {};"
        "badFn.toString = () => { throw new Error('c'); };"
        "console.log();"
        "console.log({ toJSON() { console.log('nested'); return 'outer'; } });"
        "console.log({ toJSON() { throw new Error('a'); },"
        "              toString() { return 'from_toString'; } });"
        "console.log({ toJSON() { throw new Error('a'); },"
        "              toString() { throw new Error('b'); } });"
        "console.log(badFn);"
        "let constructThrew = false;"
        "try { new console.log(); } catch (e) {"
        "  constructThrew = e instanceof TypeError;"
        "}"
        "constructThrew");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetResponse(*result), "true");
    EXPECT_EQ(GetConsoleLogs(*result),
              "[log]\n"
              "[log] \"outer\"\n"
              "[log] from_toString\n"
              "[log] [Unserializable]\n"
              "[log] [Unserializable]");
  }

  // Capturing forwards calls through to the original console method, preserving
  // both its return value and any exception it throws.
  {
    ASSERT_TRUE(content::ExecJs(web_contents(),
                                "window._forwardedCalls = [];"
                                "const nativeLog = console.log;"
                                "window._spyLog = (...args) => {"
                                "  window._forwardedCalls.push(args.join(':'));"
                                "  nativeLog.apply(console, args);"
                                "  return 'spy_ret';"
                                "};"
                                "console.log = window._spyLog;"
                                "window._spyWarn = () => {"
                                "  throw new Error('spy_boom');"
                                "};"
                                "console.warn = window._spyWarn;",
                                content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                                ISOLATED_WORLD_ID_ACTOR));
    auto result = RunExecuteJsTool(
        "const ret = console.log('pass', 123);"
        "let errMsg = '';"
        "try { console.warn('boom_msg'); } catch (e) { errMsg = e.message; }"
        "ret + '|' + errMsg");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetResponse(*result), "\"spy_ret|spy_boom\"");
    EXPECT_EQ(GetConsoleLogs(*result), "[log] pass 123\n[warn] boom_msg");
    EXPECT_EQ(
        "pass:123",
        content::EvalJs(web_contents(), "window._forwardedCalls.join(',')",
                        content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                        ISOLATED_WORLD_ID_ACTOR));
    EXPECT_EQ(true, content::EvalJs(web_contents(),
                                    "console.log === window._spyLog &&"
                                    "console.warn === window._spyWarn",
                                    content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                                    ISOLATED_WORLD_ID_ACTOR));
  }

  // ReadOnly + DontDelete console methods are skipped without breaking capture
  // of the remaining writable methods.
  {
    ASSERT_TRUE(content::ExecJs(web_contents(),
                                "window._roWarnCalls = 0;"
                                "Object.defineProperty(console, 'warn', {"
                                "  value: () => { ++window._roWarnCalls; },"
                                "  writable: false,"
                                "  configurable: false,"
                                "});",
                                content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                                ISOLATED_WORLD_ID_ACTOR));
    auto result = RunExecuteJsTool(
        "console.log('still_captured'); console.warn('skipped'); 'ok'");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetConsoleLogs(*result), "[log] still_captured");
    EXPECT_EQ(1, content::EvalJs(web_contents(), "window._roWarnCalls",
                                 content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                                 ISOLATED_WORLD_ID_ACTOR));
  }

  // Overriding console.log mid-execution preserves the script's replacement
  // instead of clobbering it during restoration.
  {
    auto result = RunExecuteJsTool(
        "window._customLogCalls = [];"
        "window._customLog = (...args) => {"
        "  window._customLogCalls.push(args.join(':'));"
        "};"
        "console.log('before_override');"
        "console.log = window._customLog;"
        "console.log('after_override');"
        "'ok'");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetResponse(*result), "\"ok\"");
    EXPECT_EQ(GetConsoleLogs(*result), "[log] before_override");
    EXPECT_EQ(
        "after_override",
        content::EvalJs(web_contents(), "window._customLogCalls.join(',')",
                        content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                        ISOLATED_WORLD_ID_ACTOR));
    EXPECT_EQ(true, content::EvalJs(web_contents(),
                                    "console.log === window._customLog",
                                    content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                                    ISOLATED_WORLD_ID_ACTOR));
  }

  // Navigate fresh before sealing console so all methods start default.
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  // Sealing console or changing attributes to non-enumerable + non-configurable
  // (while writable) during execution still restores the original methods
  // instead of leaving the capture wrapper installed.
  {
    ASSERT_TRUE(content::ExecJs(
        web_contents(),
        "window._origLog = console.log; window._origInfo = console.info;",
        content::EXECUTE_SCRIPT_DEFAULT_OPTIONS, ISOLATED_WORLD_ID_ACTOR));
    auto result = RunExecuteJsTool(
        "console.log('sealed');"
        "Object.defineProperty(console, 'info',"
        "  { enumerable: false, configurable: false });"
        "Object.seal(console);"
        "'ok'");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetResponse(*result), "\"ok\"");
    EXPECT_EQ(GetConsoleLogs(*result), "[log] sealed");
    EXPECT_EQ(true, content::EvalJs(web_contents(),
                                    "console.log === window._origLog &&"
                                    "console.info === window._origInfo",
                                    content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                                    ISOLATED_WORLD_ID_ACTOR));
  }

  // Navigate fresh so console is unsealed for the remaining descriptor tests.
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  // Inherited console methods (had_own_property == false) are deleted on
  // restore, and if the script seals the inheriting console object, the
  // fallback overwrites the wrapper with the inherited original function.
  {
    ASSERT_TRUE(content::ExecJs(
        web_contents(),
        "window._protoConsole = console;"
        "window.console = Object.create(window._protoConsole);",
        content::EXECUTE_SCRIPT_DEFAULT_OPTIONS, ISOLATED_WORLD_ID_ACTOR));
    auto result = RunExecuteJsTool("console.log('inherited'); 'ok'");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetConsoleLogs(*result), "[log] inherited");
    EXPECT_EQ(
        true,
        content::EvalJs(
            web_contents(),
            "!Object.prototype.hasOwnProperty.call(console, 'log') &&"
            "console.log === window._protoConsole.log",
            content::EXECUTE_SCRIPT_DEFAULT_OPTIONS, ISOLATED_WORLD_ID_ACTOR));

    auto sealed_result = RunExecuteJsTool(
        "console.log('inherited_sealed'); Object.seal(console); 'ok'");
    ASSERT_TRUE(sealed_result);
    EXPECT_EQ(sealed_result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetConsoleLogs(*sealed_result), "[log] inherited_sealed");
    EXPECT_EQ(true, content::EvalJs(web_contents(),
                                    "console.log === window._protoConsole.log",
                                    content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                                    ISOLATED_WORLD_ID_ACTOR));

    ASSERT_TRUE(content::ExecJs(
        web_contents(),
        "window.console = window._protoConsole; delete window._protoConsole;",
        content::EXECUTE_SCRIPT_DEFAULT_OPTIONS, ISOLATED_WORLD_ID_ACTOR));
  }

  // Replacing console.log with a throwing/looping accessor does not hang or
  // fail restoration, and subsequent invocations still capture other methods.
  {
    auto result = RunExecuteJsTool(
        "console.log('before_redefine');"
        "Object.defineProperty(console, 'log', {"
        "  get() { while (true) {} },"
        "  configurable: true,"
        "});"
        "'ok'");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetResponse(*result), "\"ok\"");
    EXPECT_EQ(GetConsoleLogs(*result), "[log] before_redefine");

    auto next = RunExecuteJsTool("console.info('still_works'); 'ok2'");
    ASSERT_TRUE(next);
    EXPECT_EQ(next->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetResponse(*next), "\"ok2\"");
    EXPECT_EQ(GetConsoleLogs(*next), "[info] still_works");
  }

  // Replacing window.console with a getter skips wrapping without invoking it.
  {
    ASSERT_TRUE(content::ExecJs(
        web_contents(),
        "window._consoleGetterHit = false;"
        "Object.defineProperty(window, 'console', {"
        "  get() { window._consoleGetterHit = true; while (true) {} },"
        "  configurable: true,"
        "});",
        content::EXECUTE_SCRIPT_DEFAULT_OPTIONS, ISOLATED_WORLD_ID_ACTOR));
    auto result = RunExecuteJsTool("42");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetResponse(*result), "42");
    EXPECT_EQ(GetConsoleLogs(*result), "");
    EXPECT_EQ(false, content::EvalJs(web_contents(), "window._consoleGetterHit",
                                     content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                                     ISOLATED_WORLD_ID_ACTOR));
  }

  // Replacing console with a Proxy skips wrapping without running traps.
  {
    ASSERT_TRUE(content::ExecJs(
        web_contents(),
        "window._proxyTrapHit = false;"
        "Object.defineProperty(window, 'console', {"
        "  value: new Proxy({}, {"
        "    defineProperty() { window._proxyTrapHit = true; return true; },"
        "    getOwnPropertyDescriptor() { window._proxyTrapHit = true; },"
        "  }),"
        "  writable: true,"
        "  configurable: true,"
        "});",
        content::EXECUTE_SCRIPT_DEFAULT_OPTIONS, ISOLATED_WORLD_ID_ACTOR));
    auto result = RunExecuteJsTool("42");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetResponse(*result), "42");
    EXPECT_EQ(GetConsoleLogs(*result), "");
    EXPECT_EQ(false, content::EvalJs(web_contents(), "window._proxyTrapHit",
                                     content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                                     ISOLATED_WORLD_ID_ACTOR));
  }
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest,
                       ConsoleLogsNormalizesDomAndBuiltins) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  SaveActorConsoleMethods(web_contents());

  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "document.body.innerHTML = `"
      "  <button id='log-btn' role='button' aria-label='Save Item'"
      "          style='width:80px;height:30px;'>Save</button>"
      "  <ul>"
      "    <li class='row-item'>First</li>"
      "    <li class='row-item'>Second</li>"
      "  </ul>`;"));

  // DOM Element, NodeList, HTMLCollection, Map, Set, nested BigInt, and
  // DOMException normalize consistently with script return values instead of
  // logging "{}".
  {
    auto result = RunExecuteJsTool(
        "const btn = document.getElementById('log-btn');"
        "console.log(btn);"
        "console.log(document.querySelectorAll('li.row-item'));"
        "console.log(document.getElementsByClassName('row-item'));"
        "console.log(new Map([['btn', btn]]), new Set(['a', 1]));"
        "console.log({ btn, big: 12345678901234567890n,"
        "              err: new DOMException('bad', 'NotAllowedError') });");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<std::string> logs = GetConsoleLogs(*result);
    ASSERT_TRUE(logs.has_value());
    std::vector<std::string> lines = base::SplitString(
        *logs, "\n", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
    ASSERT_EQ(lines.size(), 5u);

    // Line 0: single DOM Element.
    ASSERT_THAT(lines[0], StartsWith("[log] "));
    std::optional<base::Value> el = base::JSONReader::Read(
        std::string_view(lines[0]).substr(6), base::JSON_PARSE_RFC);
    ASSERT_TRUE(el && el->is_dict());
    EXPECT_THAT(el->GetDict().FindString("tag"), Pointee(Eq("button")));
    EXPECT_THAT(el->GetDict().FindString("id"), Pointee(Eq("log-btn")));
    EXPECT_THAT(el->GetDict().FindString("ariaLabel"),
                Pointee(Eq("Save Item")));
    EXPECT_THAT(el->GetDict().FindString("text"), Pointee(Eq("Save")));
    EXPECT_TRUE(el->GetDict().FindDict("center_0_999"));

    // Line 1: NodeList.
    ASSERT_THAT(lines[1], StartsWith("[log] "));
    std::optional<base::Value> node_list = base::JSONReader::Read(
        std::string_view(lines[1]).substr(6), base::JSON_PARSE_RFC);
    ASSERT_TRUE(node_list && node_list->is_list());
    ASSERT_EQ(node_list->GetList().size(), 2u);
    ASSERT_TRUE(node_list->GetList()[0].is_dict());
    EXPECT_THAT(node_list->GetList()[0].GetDict().FindString("tag"),
                Pointee(Eq("li")));
    EXPECT_THAT(node_list->GetList()[0].GetDict().FindString("text"),
                Pointee(Eq("First")));
    EXPECT_THAT(node_list->GetList()[1].GetDict().FindString("text"),
                Pointee(Eq("Second")));

    // Line 2: HTMLCollection.
    ASSERT_THAT(lines[2], StartsWith("[log] "));
    std::optional<base::Value> html_collection = base::JSONReader::Read(
        std::string_view(lines[2]).substr(6), base::JSON_PARSE_RFC);
    ASSERT_TRUE(html_collection && html_collection->is_list());
    EXPECT_EQ(html_collection->GetList().size(), 2u);

    // Line 3: Map and Set across multiple console arguments.
    EXPECT_THAT(lines[3], HasSubstr("[[\"btn\",{"));
    EXPECT_THAT(lines[3], HasSubstr("\"id\":\"log-btn\""));
    EXPECT_THAT(lines[3], EndsWith(" [\"a\",1]"));

    // Line 4: Nested Element, BigInt, and DOMException.
    ASSERT_THAT(lines[4], StartsWith("[log] "));
    std::optional<base::Value> nested = base::JSONReader::Read(
        std::string_view(lines[4]).substr(6), base::JSON_PARSE_RFC);
    ASSERT_TRUE(nested && nested->is_dict());
    const base::DictValue* nested_btn = nested->GetDict().FindDict("btn");
    ASSERT_TRUE(nested_btn);
    EXPECT_THAT(nested_btn->FindString("id"), Pointee(Eq("log-btn")));
    EXPECT_THAT(nested->GetDict().FindString("big"),
                Pointee(Eq("12345678901234567890")));
    const base::DictValue* nested_err = nested->GetDict().FindDict("err");
    ASSERT_TRUE(nested_err);
    EXPECT_THAT(nested_err->FindString("name"), Pointee(Eq("NotAllowedError")));
    EXPECT_THAT(nested_err->FindString("message"), Pointee(Eq("bad")));
  }

  // Top-level DOMException formats via ToString() consistently with Error.
  {
    auto result = RunExecuteJsTool(
        "console.error(new TypeError('bad_type'));"
        "console.error(new DOMException('bad_dom', 'NotAllowedError'));");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetConsoleLogs(*result),
              "[error] TypeError: bad_type\n"
              "[error] NotAllowedError: bad_dom");
  }

  // Async console.log(element) and BigInt inside a Promise callback normalize
  // and format cleanly (exercising lazy async watchdog arming for both Object
  // and BigInt arguments).
  {
    auto result = RunExecuteJsTool(
        "new Promise(resolve => setTimeout(() => {"
        "  console.log('big', 123456789012345678901234567890n);"
        "  console.log(document.getElementById('log-btn'));"
        "  resolve('ok');"
        "}, 20));");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<std::string> logs = GetConsoleLogs(*result);
    ASSERT_TRUE(logs.has_value());
    std::vector<std::string> lines = base::SplitString(
        *logs, "\n", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
    ASSERT_EQ(lines.size(), 2u);
    EXPECT_EQ(lines[0], "[log] big 123456789012345678901234567890");
    ASSERT_THAT(lines[1], StartsWith("[log] "));
    std::optional<base::Value> el = base::JSONReader::Read(
        std::string_view(lines[1]).substr(6), base::JSON_PARSE_RFC);
    ASSERT_TRUE(el && el->is_dict());
    EXPECT_THAT(el->GetDict().FindString("tag"), Pointee(Eq("button")));
    EXPECT_THAT(el->GetDict().FindString("id"), Pointee(Eq("log-btn")));
  }

  // Mutating Object.prototype.toJSON or Array.prototype.toJSON cannot hijack
  // normalized DOM elements or normalized collection arrays.
  {
    auto result = RunExecuteJsTool(
        "Object.prototype.toJSON = () => 'hijacked';"
        "Array.prototype.toJSON = () => 'hijacked';"
        "try {"
        "  console.log(document.getElementById('log-btn'));"
        "  console.log(document.querySelectorAll('li.row-item'));"
        "  console.log(document.getElementsByClassName('row-item'));"
        "  console.log(new Set(['a', 1]));"
        "  console.log(new Map([['k', 'v']]));"
        "} finally {"
        "  delete Object.prototype.toJSON;"
        "  delete Array.prototype.toJSON;"
        "}");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
    std::optional<std::string> logs = GetConsoleLogs(*result);
    ASSERT_TRUE(logs.has_value());
    std::vector<std::string> lines = base::SplitString(
        *logs, "\n", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
    ASSERT_EQ(lines.size(), 5u);

    ASSERT_THAT(lines[0], StartsWith("[log] "));
    std::optional<base::Value> el = base::JSONReader::Read(
        std::string_view(lines[0]).substr(6), base::JSON_PARSE_RFC);
    ASSERT_TRUE(el && el->is_dict());
    EXPECT_THAT(el->GetDict().FindString("tag"), Pointee(Eq("button")));
    EXPECT_THAT(el->GetDict().FindString("id"), Pointee(Eq("log-btn")));

    ASSERT_THAT(lines[1], StartsWith("[log] "));
    std::optional<base::Value> node_list = base::JSONReader::Read(
        std::string_view(lines[1]).substr(6), base::JSON_PARSE_RFC);
    ASSERT_TRUE(node_list && node_list->is_list());
    ASSERT_EQ(node_list->GetList().size(), 2u);
    ASSERT_TRUE(node_list->GetList()[0].is_dict());
    EXPECT_THAT(node_list->GetList()[0].GetDict().FindString("tag"),
                Pointee(Eq("li")));

    ASSERT_THAT(lines[2], StartsWith("[log] "));
    std::optional<base::Value> html_collection = base::JSONReader::Read(
        std::string_view(lines[2]).substr(6), base::JSON_PARSE_RFC);
    ASSERT_TRUE(html_collection && html_collection->is_list());
    EXPECT_EQ(html_collection->GetList().size(), 2u);

    EXPECT_EQ(lines[3], "[log] [\"a\",1]");
    EXPECT_EQ(lines[4], "[log] [[\"k\",\"v\"]]");
  }

  // Infinite loop inside a getter during console normalization is bounded by
  // the script timeout and restores console methods.
  {
    auto result =
        RunExecuteJsTool("console.log({ get hang() { while (true) {} } });",
                         /*timeout_ms=*/500);
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsTimeout);
    EXPECT_EQ(GetConsoleLogs(*result), std::nullopt);
    EXPECT_TRUE(AreActorConsoleMethodsRestored(web_contents()));
  }

  // Infinite loop inside a getter at a trailing argument (after a primitive
  // prefix) during an async console.log callback still lazily arms the async
  // watchdog, drops the partial line, lets the async callback continue after
  // swallowing the formatting timeout, restores console methods, and does not
  // hang the renderer. Uses MessageChannel instead of setTimeout to avoid timer
  // throttling while still running outside the synchronous MicrotasksScope.
  {
    auto result = RunExecuteJsTool(
        "window._afterAsyncHang = false;"
        "new Promise(() => {"
        "  const ch = new MessageChannel();"
        "  ch.port1.onmessage = () => {"
        "    console.log('before_async_hang');"
        "    console.log('prefix_dropped', { get hang() { while (true) {} } });"
        "    console.log('after_async_hang');"
        "    window._afterAsyncHang = true;"
        "  };"
        "  ch.port2.postMessage(null);"
        "});",
        /*timeout_ms=*/1500);
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsTimeout);
    EXPECT_EQ(GetConsoleLogs(*result), "[log] before_async_hang");
    EXPECT_TRUE(AreActorConsoleMethodsRestored(web_contents()));
    EXPECT_EQ(true, content::EvalJs(web_contents(), "window._afterAsyncHang",
                                    content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                                    ISOLATED_WORLD_ID_ACTOR));

    // Subsequent ExecuteJs calls still succeed promptly.
    auto follow_up = RunExecuteJsTool("2 + 2");
    ASSERT_TRUE(follow_up);
    EXPECT_EQ(follow_up->code, mojom::ActionResultCode::kOk);
    EXPECT_EQ(GetResponse(*follow_up), "4");
  }
}

class ActorToolsExecuteJsDialogInterceptionTest
    : public ActorToolsExecuteJsTest {
 public:
  ActorToolsExecuteJsDialogInterceptionTest() {
    dialog_features_.InitAndEnableFeature(kActorInterceptJavaScriptDialogs);
  }

 private:
  base::test::ScopedFeatureList dialog_features_;
};

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsDialogInterceptionTest,
                       InterceptsJavaScriptDialogs) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto action_result = RunExecuteJsToolWithLatencyInfo(
      "(() => {"
      "  window.alert('Saved');"
      "  const confirmed = window.confirm('Continue?');"
      "  const prompted = window.prompt('Name?', 'Alice');"
      "  return {confirmed, prompted};"
      "})()");
  ASSERT_TRUE(action_result);
  EXPECT_EQ(action_result->tool_result.deprecated_action_result()->code,
            mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*action_result->tool_result.deprecated_action_result()),
            R"({"confirmed":false,"prompted":null})");

  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);
  EXPECT_FALSE(tab_modal_manager->IsShowingDialogForTesting());

  ASSERT_EQ(action_result->javascript_dialogs.size(), 3u);
  EXPECT_EQ(action_result->javascript_dialogs[0].type,
            JavaScriptDialogType::kAlert);
  EXPECT_EQ(action_result->javascript_dialogs[0].dialog_message, "Saved");
  EXPECT_EQ(action_result->javascript_dialogs[1].type,
            JavaScriptDialogType::kConfirm);
  EXPECT_EQ(action_result->javascript_dialogs[1].dialog_message, "Continue?");
  EXPECT_EQ(action_result->javascript_dialogs[2].type,
            JavaScriptDialogType::kPrompt);
  EXPECT_EQ(action_result->javascript_dialogs[2].dialog_message, "Name?");

  // Dialog buffer was drained by the previous action.
  auto follow_up = RunExecuteJsToolWithLatencyInfo("2 + 2");
  ASSERT_TRUE(follow_up);
  EXPECT_EQ(follow_up->tool_result.deprecated_action_result()->code,
            mojom::ActionResultCode::kOk);
  EXPECT_TRUE(follow_up->javascript_dialogs.empty());
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsDialogInterceptionTest,
                       InterceptsAsyncAlertInPromise) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto action_result = RunExecuteJsToolWithLatencyInfo(
      "new Promise(resolve => {"
      "  setTimeout(() => {"
      "    window.alert('Async confirmation');"
      "    resolve('ok');"
      "  }, 30);"
      "})");
  ASSERT_TRUE(action_result);
  EXPECT_EQ(action_result->tool_result.deprecated_action_result()->code,
            mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*action_result->tool_result.deprecated_action_result()),
            "\"ok\"");
  ASSERT_EQ(action_result->javascript_dialogs.size(), 1u);
  EXPECT_EQ(action_result->javascript_dialogs[0].type,
            JavaScriptDialogType::kAlert);
  EXPECT_EQ(action_result->javascript_dialogs[0].dialog_message,
            "Async confirmation");
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsDialogInterceptionTest,
                       PreservesInterceptedDialogsOnScriptFailure) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto action_result = RunExecuteJsToolWithLatencyInfo(
      "(async () => {"
      "  window.alert('Before crash');"
      "  throw new Error('boom');"
      "})()");
  ASSERT_TRUE(action_result);
  EXPECT_EQ(action_result->tool_result.deprecated_action_result()->code,
            mojom::ActionResultCode::kExecuteJsScriptFailed);
  ASSERT_EQ(action_result->javascript_dialogs.size(), 1u);
  EXPECT_EQ(action_result->javascript_dialogs[0].type,
            JavaScriptDialogType::kAlert);
  EXPECT_EQ(action_result->javascript_dialogs[0].dialog_message,
            "Before crash");
}

// Both `kActorExecuteJsIsolatedWorldCsp` and
// `kActorExecuteJsIsolatedWorldTrustedTypes` are enabled by default, so the
// actor's isolated world blocks network fetches and raw HTML/script DOM sinks
// without explicit feature overrides.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTest,
                       EnforcesCspAndTrustedTypesByDefault) {
  EXPECT_TRUE(base::FeatureList::IsEnabled(kActorExecuteJsIsolatedWorldCsp));
  EXPECT_TRUE(
      base::FeatureList::IsEnabled(kActorExecuteJsIsolatedWorldTrustedTypes));

  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  mojom::ActionResultPtr fetch_result = RunExecuteJsTool(
      "fetch('/title2.html').then(() => 'allowed', e => e.name)");
  ASSERT_TRUE(fetch_result);
  EXPECT_EQ(GetResponse(*fetch_result), "\"TypeError\"");

  mojom::ActionResultPtr srcdoc_result = RunExecuteJsTool(
      "const iframe = document.createElement('iframe');"
      "iframe.srcdoc = '<b>blocked</b>';");
  ASSERT_TRUE(srcdoc_result);
  EXPECT_EQ(srcdoc_result->code,
            mojom::ActionResultCode::kExecuteJsScriptFailed);
  EXPECT_THAT(
      GetJsErrorMessage(*srcdoc_result),
      Optional(AllOf(HasSubstr("TypeError"), HasSubstr("TrustedHTML"))));
}

// With `kActorExecuteJsIsolatedWorldCsp` and
// `kActorExecuteJsIsolatedWorldTrustedTypes` disabled, the actor's world has no
// policy of its own, so its scripts can still evaluate strings, assign HTML
// sinks, and make network requests.
class ActorToolsExecuteJsCspDisabledTest : public ActorToolsExecuteJsTest {
 public:
  ActorToolsExecuteJsCspDisabledTest() {
    csp_feature_.InitWithFeatures({},
                                  {kActorExecuteJsIsolatedWorldCsp,
                                   kActorExecuteJsIsolatedWorldTrustedTypes});
  }

 private:
  base::test::ScopedFeatureList csp_feature_;
};

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsCspDisabledTest,
                       EvalAndFetchAllowed) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  mojom::ActionResultPtr result = RunExecuteJsTool("eval('1 + 1')");
  ASSERT_TRUE(result);
  EXPECT_EQ(GetResponse(*result), "2");

  result = RunExecuteJsTool(
      "fetch('/title2.html').then(() => 'allowed', e => e.name)");
  ASSERT_TRUE(result);
  EXPECT_EQ(GetResponse(*result), "\"allowed\"");
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsCspDisabledTest,
                       IframeSrcdocAllowed) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  mojom::ActionResultPtr result = RunExecuteJsTool(
      "const iframe = document.createElement('iframe');"
      "iframe.srcdoc = '<b>allowed</b>';"
      "document.body.appendChild(iframe);"
      "iframe.srcdoc;");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*result), "\"<b>allowed</b>\"");
}

class ActorToolsExecuteJsCspTest : public ActorToolsExecuteJsTest {
 public:
  ActorToolsExecuteJsCspTest() {
    csp_feature_.InitWithFeatures({kActorExecuteJsIsolatedWorldCsp},
                                  {kActorExecuteJsIsolatedWorldTrustedTypes});
  }

 private:
  base::test::ScopedFeatureList csp_feature_;
};

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsCspTest, EvalBlocked) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  mojom::ActionResultPtr result = RunExecuteJsTool(
      "[() => eval('1'), () => new Function('return 1')()].map(f => {"
      "  try {"
      "    f();"
      "    return 'allowed';"
      "  } catch (e) {"
      "    return e.name;"
      "  }"
      "})");
  ASSERT_TRUE(result);
  EXPECT_EQ(GetResponse(*result), "[\"EvalError\",\"EvalError\"]");
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsCspTest, FetchBlocked) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  constexpr char kFetchScript[] =
      "fetch('/title2.html').then(() => 'allowed', e => e.name)";
  ASSERT_EQ("allowed", content::EvalJs(web_contents(), kFetchScript));

  // fetch() rejects with a TypeError when the request fails, which includes
  // being blocked by CSP. The same request succeeds from the main world.
  mojom::ActionResultPtr result = RunExecuteJsTool(kFetchScript);
  ASSERT_TRUE(result);
  EXPECT_EQ(GetResponse(*result), "\"TypeError\"");
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsCspTest, ImageBlocked) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  // Each world uses its own URL, so that the image isn't served from a cache.
  constexpr char kLoadImageScript[] =
      "new Promise(resolve => {"
      "  const img = new Image();"
      "  img.onload = () => resolve('loaded');"
      "  img.onerror = () => resolve('blocked');"
      "  img.src = $1;"
      "})";
  ASSERT_EQ("loaded",
            content::EvalJs(web_contents(),
                            content::JsReplace(kLoadImageScript,
                                               "/load_image/image.png?main")));

  mojom::ActionResultPtr result = RunExecuteJsTool(
      content::JsReplace(kLoadImageScript, "/load_image/image.png?actor"));
  ASSERT_TRUE(result);
  EXPECT_EQ(GetResponse(*result), "\"blocked\"");
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsCspTest, InjectedScriptDoesNotRun) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  mojom::ActionResultPtr result = RunExecuteJsTool(
      "const script = document.createElement('script');"
      "script.id = 'injected-script';"
      "script.textContent = 'window.injected = true;';"
      "document.body.append(script);");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(false, content::EvalJs(web_contents(), "!!window.injected"));
  // The policy only stops the script from running. The element is still
  // added to the DOM, where the page can see it and its content.
  EXPECT_EQ("window.injected = true;",
            content::EvalJs(
                web_contents(),
                "document.getElementById('injected-script').textContent"));
}

// The actor's world is also restricted, so its script can't add inline event
// handlers, which would run in the main world.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsCspTest, InlineEventHandlerBlocked) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  constexpr char kAddButtonScript[] =
      "{"
      "  const button = document.createElement('button');"
      "  button.id = $1;"
      "  button.setAttribute('onclick', 'window.handlersRan.push(this.id);');"
      "  document.body.append(button);"
      "}";
  ASSERT_TRUE(content::ExecJs(web_contents(), "window.handlersRan = [];"));
  ASSERT_TRUE(content::ExecJs(web_contents(),
                              content::JsReplace(kAddButtonScript, "main")));

  mojom::ActionResultPtr result =
      RunExecuteJsTool(content::JsReplace(kAddButtonScript, "actor"));
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);

  // Only the handler that the page added runs when the page clicks both
  // buttons.
  EXPECT_EQ("main", content::EvalJs(web_contents(),
                                    "document.getElementById('main').click();"
                                    "document.getElementById('actor').click();"
                                    "window.handlersRan.join()"));
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsCspTest, MainWorldUnaffected) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  // Run a script in the actor's world first, so that the world and its policy
  // are set up before checking that the main world can still use eval().
  mojom::ActionResultPtr result = RunExecuteJsTool("1 + 1");
  ASSERT_TRUE(result);
  ASSERT_EQ(GetResponse(*result), "2");

  EXPECT_EQ(2, content::EvalJs(web_contents(), "eval('1 + 1')"));
}

// The result normalizer runs in the actor's isolated world too.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsCspTest, ResultNormalized) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  mojom::ActionResultPtr result = RunExecuteJsTool("document.body");
  ASSERT_TRUE(result);
  ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
  std::optional<base::Value> parsed = ParseJsonResponse(*result);
  ASSERT_TRUE(parsed && parsed->is_dict());
  EXPECT_THAT(parsed->GetDict().FindStr("tag"), Optional(Eq("body")));
}

// Scripts can't read or write the page's cookies with document.cookie, e.g. to
// return them in the result.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsCspTest, DocumentCookieBlocked) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  ASSERT_TRUE(content::ExecJs(web_contents(), "document.cookie = 'secret=1'"));
  // Evaluates to the outcome of reading and of writing document.cookie.
  static constexpr char kAccessCookies[] = R"(
      (() => {
        const outcomes = [];
        try {
          outcomes.push(document.cookie);
        } catch (e) {
          outcomes.push(e.name);
        }
        try {
          document.cookie = 'written=1';
          outcomes.push('written');
        } catch (e) {
          outcomes.push(e.name);
        }
        return outcomes.join();
      })())";

  auto result = RunExecuteJsTool(kAccessCookies);
  ASSERT_TRUE(result);
  EXPECT_EQ(GetResponse(*result), "\"SecurityError,SecurityError\"");

  // The page itself can still access its cookies, and the script didn't write
  // any.
  EXPECT_EQ("secret=1", content::EvalJs(web_contents(), "document.cookie"));
}

// Nor can scripts use the Cookie Store API.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsCspTest, CookieStoreBlocked) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  auto result = RunExecuteJsTool("window.cookieStore === null");
  ASSERT_TRUE(result);
  EXPECT_EQ(GetResponse(*result), "true");

  // The page itself can use the API.
  EXPECT_EQ(true, content::EvalJs(web_contents(),
                                  "window.cookieStore instanceof CookieStore"));
}

// Scripts access a same-origin frame's cookies through the frame's own instance
// of the isolated world, which can't access cookies either.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsCspTest,
                       SameOriginFrameCookiesBlocked) {
  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GetTestPageUrl("/iframe.html")));
  // Evaluates to the outcome of reading the frame's document.cookie, and
  // whether the frame's cookieStore is null.
  static constexpr char kAccessFrameCookies[] = R"(
      (() => {
        const frame = document.getElementById('test').contentWindow;
        const outcomes = [];
        try {
          outcomes.push(frame.document.cookie);
        } catch (e) {
          outcomes.push(e.name);
        }
        outcomes.push(frame.cookieStore === null);
        return outcomes.join();
      })())";

  auto result = RunExecuteJsTool(kAccessFrameCookies);
  ASSERT_TRUE(result);
  EXPECT_EQ(GetResponse(*result), "\"SecurityError,true\"");
}

// When kActorExecuteJsIsolatedWorldCsp is disabled, the actor's isolated world
// is not marked restricted and retains access to storage APIs and workers.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsCspDisabledTest,
                       StorageAndWorkersAllowedWhenUnrestricted) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "localStorage.setItem('k', 'v');"
                              "sessionStorage.setItem('sk', 'sv');"));

  mojom::ActionResultPtr result = RunExecuteJsTool(R"(
    (async () => {
      const idbOk = await new Promise((resolve, reject) => {
        const req = indexedDB.open('allowed-db', 1);
        req.onsuccess = () => { req.result.close(); resolve(true); };
        req.onerror = () => reject(req.error);
      });
      const cacheOk = !!(await caches.open('allowed-cache'));
      const dir = await navigator.storage.getDirectory();
      const workerUrl = URL.createObjectURL(
          new Blob(['self.postMessage("pong");'],
                   {type: 'application/javascript'}));
      const workerMsg = await new Promise(resolve => {
        const w = new Worker(workerUrl);
        w.onmessage = e => { w.terminate(); resolve(e.data); };
      });
      URL.revokeObjectURL(workerUrl);
      return [
        localStorage.getItem('k'),
        sessionStorage.getItem('sk'),
        idbOk,
        cacheOk,
        dir.kind,
        workerMsg,
      ];
    })()
  )");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*result),
            "[\"v\",\"sv\",true,true,\"directory\",\"pong\"]");
}

// DOM Storage (including via a same-origin iframe) and cross-document `storage`
// events are blocked in the actor's isolated world without affecting the main
// world or other isolated worlds. Detailed semantics are covered by Blink unit
// tests.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsCspTest, DomStorageBlocked) {
  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GetTestPageUrl("/iframe.html")));
  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "localStorage.setItem('secret', 'local-val');"
                              "sessionStorage.setItem('secret', 'sess-val');"));

  mojom::ActionResultPtr result = RunExecuteJsTool(R"(
    (() => {
      window._actorStorageEvents = [];
      window.addEventListener('storage', e => {
        window._actorStorageEvents.push(e.key);
      });
      const frame = document.getElementById('test').contentWindow;
      return [
        () => window.localStorage,
        () => window.sessionStorage,
        () => frame.localStorage,
      ].map(fn => {
        try { fn(); return 'allowed'; } catch (e) { return e.name; }
      });
    })()
  )");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*result),
            "[\"SecurityError\",\"SecurityError\",\"SecurityError\"]");

  // A cross-document `storage` event from a same-origin frame reaches the main
  // world, but not the actor's isolated world.
  EXPECT_EQ("evt=1", content::EvalJs(web_contents(), R"(
              new Promise(resolve => {
                window.addEventListener('storage', e => {
                  resolve(e.key + '=' + e.newValue);
                }, {once: true});
                document.getElementById('test').contentWindow.localStorage
                    .setItem('evt', '1');
              })
            )"));
  mojom::ActionResultPtr events =
      RunExecuteJsTool("window._actorStorageEvents");
  ASSERT_TRUE(events);
  EXPECT_EQ(events->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*events), "[]");

  EXPECT_EQ("local-val",
            content::EvalJs(web_contents(), "localStorage.getItem('secret')"));
  EXPECT_EQ("sess-val", content::EvalJs(web_contents(),
                                        "sessionStorage.getItem('secret')"));
  EXPECT_EQ("local-val",
            content::EvalJs(web_contents(), "localStorage.getItem('secret')",
                            content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                            ISOLATED_WORLD_ID_EXTENSIONS));
}

// Smoke-checks one entry point per sibling origin-scoped storage API category.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsCspTest,
                       OriginScopedStorageApisBlocked) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  mojom::ActionResultPtr result = RunExecuteJsTool(R"(
    (async () => {
      const trySync = fn => {
        try { fn(); return 'allowed'; } catch (e) { return e.name; }
      };
      const tryAsync = async fn => {
        try { await fn(); return 'allowed'; } catch (e) { return e.name; }
      };
      // window.indexedDB itself never throws; its operations are gated.
      const idb = window.indexedDB;
      return [
        trySync(() => idb.open('actor-test-db', 1)),
        trySync(() => window.caches),
        await tryAsync(() => navigator.storage.getDirectory()),
        await tryAsync(() => navigator.storage.estimate()),
        await tryAsync(() => navigator.storageBuckets.open('actor-bucket')),
        await new Promise(resolve => {
          navigator.webkitTemporaryStorage.queryUsageAndQuota(
              () => resolve('allowed'), e => resolve(e.name));
        }),
        await new Promise(resolve => {
          window.webkitRequestFileSystem(
              window.TEMPORARY, 1024,
              () => resolve('allowed'), e => resolve(e.name));
        }),
      ];
    })()
  )");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*result),
            "[\"SecurityError\",\"SecurityError\",\"SecurityError\","
            "\"SecurityError\",\"SecurityError\",\"SecurityError\","
            "\"SecurityError\"]");

  // Main world storage remains usable.
  EXPECT_EQ(true, content::EvalJs(web_contents(),
                                  "caches.open('main-cache').then(c => !!c)"));
}

// A real `StorageAccessHandle` obtained in a same-origin subframe still blocks
// gated storage and SharedWorker accessors in the actor's isolated world.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsCspTest, StorageAccessHandleBlocked) {
  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GetTestPageUrl("/iframe.html")));

  // Run ExecuteJsTool once to configure ISOLATED_WORLD_ID_ACTOR as restricted,
  // then stop the task so PermissionContextBase's active-actor guard doesn't
  // reject requestStorageAccess() before returning a handle.
  mojom::ActionResultPtr init = RunExecuteJsTool("'ready'");
  ASSERT_TRUE(init);
  EXPECT_EQ(init->code, mojom::ActionResultCode::kOk);
  actor_keyed_service().StopTask(task_id_,
                                 ActorTask::StoppedReason::kStoppedByUser);

  content::RenderFrameHost* child_frame =
      content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_frame);
  EXPECT_EQ(true, content::EvalJs(child_frame, R"(
              document.requestStorageAccess({all: true})
                  .then(h => h.caches.keys())
                  .then(keys => Array.isArray(keys))
            )"));

  EXPECT_EQ(
      "SecurityError,SecurityError,SecurityError,SecurityError,SecurityError",
      content::EvalJs(child_frame, R"(
              (async () => {
                const handle = await document.requestStorageAccess({all: true});
                const trySync = fn => {
                  try { fn(); return 'allowed'; } catch (e) { return e.name; }
                };
                const tryAsync = async fn => {
                  try { await fn(); return 'allowed'; }
                  catch (e) { return e.name; }
                };
                const workerUrl = URL.createObjectURL(
                    new Blob([''], {type: 'application/javascript'}));
                const sharedWorkerRes =
                    trySync(() => handle.SharedWorker(workerUrl));
                URL.revokeObjectURL(workerUrl);
                return [
                  trySync(() => handle.localStorage),
                  trySync(() => handle.caches),
                  // Unlike window.indexedDB, StorageAccessHandle.indexedDB
                  // throws directly in the getter.
                  trySync(() => handle.indexedDB),
                  await tryAsync(() => handle.getDirectory()),
                  sharedWorkerRes,
                ].join(',');
              })()
            )",
                      content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                      ISOLATED_WORLD_ID_ACTOR));
}

// Spawning `Worker` or `SharedWorker` is blocked in the actor's isolated world
// so scripts cannot escape into an unrestricted worker world.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsCspTest,
                       WorkerAndSharedWorkerCreationBlocked) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  mojom::ActionResultPtr result = RunExecuteJsTool(R"(
    (() => {
      const url = URL.createObjectURL(
          new Blob(['self.postMessage("escaped");'],
                   {type: 'application/javascript'}));
      const trySync = fn => {
        try { fn(); return 'allowed'; } catch (e) { return e.name; }
      };
      const outcomes = [
        trySync(() => new Worker(url)),
        trySync(() => new SharedWorker(url)),
      ];
      URL.revokeObjectURL(url);
      return outcomes;
    })()
  )");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*result), "[\"SecurityError\",\"SecurityError\"]");

  EXPECT_EQ("ok", content::EvalJs(web_contents(), R"(
              new Promise(resolve => {
                const url = URL.createObjectURL(
                    new Blob(['self.postMessage("ok");'],
                             {type: 'application/javascript'}));
                const w = new Worker(url);
                w.onmessage = e => {
                  w.terminate();
                  URL.revokeObjectURL(url);
                  resolve(e.data);
                };
              })
            )"));
}

class ActorToolsExecuteJsTrustedTypesTest : public ActorToolsExecuteJsTest {
 public:
  ActorToolsExecuteJsTrustedTypesTest() {
    features_.InitWithFeatures({kActorExecuteJsIsolatedWorldCsp,
                                kActorExecuteJsIsolatedWorldTrustedTypes},
                               {});
  }

 private:
  base::test::ScopedFeatureList features_;
};

// Assigning raw HTML to `iframe.srcdoc` from the actor's isolated world must
// fail with a Trusted Types TypeError instead of executing script in the main
// world of the host page.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTrustedTypesTest,
                       IframeSrcdocMainWorldXssBlocked) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "window.__ghAppSessionStore = 'secret-session';"
      "window.__leaked = null;"
      "window.__cspViolations = 0;"
      "document.addEventListener('securitypolicyviolation', () => {"
      "  window.__cspViolations++;"
      "});"));

  mojom::ActionResultPtr result = RunExecuteJsTool(
      "const iframe = document.createElement('iframe');"
      "iframe.id = 'preview-frame';"
      "iframe.srcdoc = '<script>window.parent.__leaked = "
      "window.parent.__ghAppSessionStore;</script>';"
      "document.body.appendChild(iframe);");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsScriptFailed);
  EXPECT_THAT(
      GetJsErrorMessage(*result),
      Optional(AllOf(HasSubstr("TypeError"), HasSubstr("TrustedHTML"))));
  EXPECT_EQ(true, content::EvalJs(web_contents(), "window.__leaked === null"));
  EXPECT_EQ(0, content::EvalJs(web_contents(), "window.__cspViolations"));
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTrustedTypesTest,
                       HtmlAndScriptSinksAndPolicyCreationBlocked) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  mojom::ActionResultPtr result = RunExecuteJsTool(
      "const div = document.createElement('div');"
      "document.body.appendChild(div);"
      "const script = document.createElement('script');"
      "const checks = ["
      "  () => { div.innerHTML = '<b>x</b>'; },"
      "  () => { div.outerHTML = '<b>x</b>'; },"
      "  () => { div.insertAdjacentHTML('beforeend', '<b>x</b>'); },"
      "  () => { script.text = 'window.__ran = 1;'; },"
      "  () => { script.textContent = 'window.__ran = 1;'; },"
      "  () => { script.src = 'https://example.com/blocked.js'; },"
      "  () => { trustedTypes.createPolicy('p', {createHTML: s => s}); },"
      "];"
      "checks.map(fn => {"
      "  try { fn(); return 'allowed'; } catch (e) { return e.name; }"
      "});");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*result),
            "[\"TypeError\",\"TypeError\",\"TypeError\",\"TypeError\","
            "\"TypeError\",\"TypeError\",\"TypeError\"]");

  // Uncaught sink assignment reports `kExecuteJsScriptFailed` with the
  // Trusted Types TypeError in `js_error_message`.
  mojom::ActionResultPtr uncaught =
      RunExecuteJsTool("document.body.innerHTML = '<b>blocked</b>';");
  ASSERT_TRUE(uncaught);
  EXPECT_EQ(uncaught->code, mojom::ActionResultCode::kExecuteJsScriptFailed);
  EXPECT_THAT(
      GetJsErrorMessage(*uncaught),
      Optional(AllOf(HasSubstr("TypeError"), HasSubstr("TrustedHTML"))));
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTrustedTypesTest,
                       ReadOnlyDomInspectionAndSafeMutationAllowed) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "const pre = document.createElement('pre');"
                              "pre.id = 'diff-fixture';"
                              "pre.setAttribute('data-kind', 'preview');"
                              "pre.textContent = 'line1\\nline2';"
                              "document.body.appendChild(pre);"));

  mojom::ActionResultPtr result = RunExecuteJsTool(
      "const pre = document.querySelector('#diff-fixture');"
      "const note = document.createElement('div');"
      "note.textContent = 'safe';"
      "document.body.appendChild(note);"
      "({ text: pre.textContent, kind: pre.getAttribute('data-kind'),"
      "   hasRect: pre.getBoundingClientRect().width >= 0,"
      "   note: note.textContent });");
  ASSERT_TRUE(result);
  ASSERT_EQ(result->code, mojom::ActionResultCode::kOk);
  std::optional<base::Value> parsed = ParseJsonResponse(*result);
  ASSERT_TRUE(parsed && parsed->is_dict());
  EXPECT_THAT(parsed->GetDict().FindStr("text"), Optional(Eq("line1\nline2")));
  EXPECT_THAT(parsed->GetDict().FindStr("kind"), Optional(Eq("preview")));
  EXPECT_THAT(parsed->GetDict().FindBool("hasRect"), Optional(Eq(true)));
  EXPECT_THAT(parsed->GetDict().FindStr("note"), Optional(Eq("safe")));

  // Result normalization continues to work in the Trusted-Types-enforced world.
  mojom::ActionResultPtr body_result = RunExecuteJsTool("document.body");
  ASSERT_TRUE(body_result);
  ASSERT_EQ(body_result->code, mojom::ActionResultCode::kOk);
  std::optional<base::Value> body_parsed = ParseJsonResponse(*body_result);
  ASSERT_TRUE(body_parsed && body_parsed->is_dict());
  EXPECT_THAT(body_parsed->GetDict().FindStr("tag"), Optional(Eq("body")));
}

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTrustedTypesTest,
                       MainWorldUnaffectedAndNoHostViolations) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "window.__cspViolations = 0;"
      "document.addEventListener('securitypolicyviolation', () => {"
      "  window.__cspViolations++;"
      "});"));

  // Trigger a Trusted Types violation in the actor's isolated world first.
  mojom::ActionResultPtr result =
      RunExecuteJsTool("document.body.innerHTML = '<b>blocked</b>';");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kExecuteJsScriptFailed);

  // The host document must not see isolated-world violations and must remain
  // free to assign raw HTML sinks in its main world.
  EXPECT_EQ(0, content::EvalJs(web_contents(), "window.__cspViolations"));
  EXPECT_EQ("main-html",
            content::EvalJs(web_contents(),
                            "const d = document.createElement('div');"
                            "d.innerHTML = '<span>main-html</span>';"
                            "d.textContent;"));
  EXPECT_EQ(
      "main-srcdoc",
      content::EvalJs(web_contents(),
                      "new Promise(resolve => {"
                      "  const iframe = document.createElement('iframe');"
                      "  iframe.onload = () =>"
                      "      resolve(iframe.contentDocument.body.textContent);"
                      "  iframe.srcdoc = '<span>main-srcdoc</span>';"
                      "  document.body.appendChild(iframe);"
                      "});"));
}

// `kActorExecuteJsIsolatedWorldTrustedTypes` enforces Trusted Types even when
// `kActorExecuteJsIsolatedWorldCsp` is disabled, while leaving
// non-Trusted-Types capabilities (such as `fetch`) controlled solely by the CSP
// flag.
class ActorToolsExecuteJsTrustedTypesOnlyTest : public ActorToolsExecuteJsTest {
 public:
  ActorToolsExecuteJsTrustedTypesOnlyTest() {
    features_.InitWithFeatures({kActorExecuteJsIsolatedWorldTrustedTypes},
                               {kActorExecuteJsIsolatedWorldCsp});
  }

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsTrustedTypesOnlyTest,
                       EnforcesTrustedTypesIndependentlyOfCspFlag) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  mojom::ActionResultPtr srcdoc_result = RunExecuteJsTool(
      "const iframe = document.createElement('iframe');"
      "iframe.srcdoc = '<b>blocked</b>';");
  ASSERT_TRUE(srcdoc_result);
  EXPECT_EQ(srcdoc_result->code,
            mojom::ActionResultCode::kExecuteJsScriptFailed);
  EXPECT_THAT(
      GetJsErrorMessage(*srcdoc_result),
      Optional(AllOf(HasSubstr("TypeError"), HasSubstr("TrustedHTML"))));

  mojom::ActionResultPtr sinks_result = RunExecuteJsTool(
      "const div = document.createElement('div');"
      "const script = document.createElement('script');"
      "const checks = ["
      "  () => { script.src = 'https://example.com/blocked.js'; },"
      "  () => { script.text = 'window.__ran = 1;'; },"
      "  () => eval('1'),"
      "  () => { div.setAttribute('onclick', 'window.__ran = 1;'); },"
      "];"
      "checks.map(fn => {"
      "  try { fn(); return 'allowed'; } catch (e) { return e.name; }"
      "});");
  ASSERT_TRUE(sinks_result);
  EXPECT_EQ(sinks_result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*sinks_result),
            "[\"TypeError\",\"TypeError\",\"EvalError\",\"TypeError\"]");

  mojom::ActionResultPtr fetch_result = RunExecuteJsTool(
      "fetch('/title2.html').then(() => 'allowed', e => e.name)");
  ASSERT_TRUE(fetch_result);
  EXPECT_EQ(fetch_result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*fetch_result), "\"allowed\"");
}

class ActorToolsExecuteJsEnterpriseDisabledTest
    : public ActorToolsExecuteJsTest {
 public:
  ActorToolsExecuteJsEnterpriseDisabledTest() {
    features_.InitAndDisableFeature(kActorExecuteJsForEnterprise);
  }

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsEnterpriseDisabledTest,
                       BlockedOnManagedProfileAndDevice) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  Profile* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  base::UnguessableToken document_id =
      optimization_guide::DocumentIdentifierUserData::
          GetOrCreateForCurrentDocument(main_frame())
              ->token();

  {
    policy::ScopedManagementServiceOverrideForTesting profile_override(
        policy::ManagementServiceFactory::GetForProfile(profile),
        policy::EnterpriseManagementAuthority::CLOUD);
    // Verify `TimeOfUseValidation()` itself rejects before `Invoke()` runs.
    ExecuteJsToolHost host(actor_task().id(), actor_task().GetExecutionEngine(),
                           ActorSurfaceHandle::From(active_tab()->GetHandle()),
                           document_id, "window.scriptRan = true;",
                           /*timeout_ms=*/5000);
    mojom::ActionResultPtr validation_result =
        host.TimeOfUseValidation(/*last_observation=*/nullptr);
    ASSERT_TRUE(validation_result);
    EXPECT_EQ(validation_result->code, mojom::ActionResultCode::kToolUnknown);

    mojom::ActionResultPtr result =
        RunExecuteJsTool("window.scriptRan = true; 'ran'");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kToolUnknown);
    EXPECT_EQ(false, content::EvalJs(web_contents(), "!!window.scriptRan",
                                     content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                                     ISOLATED_WORLD_ID_ACTOR));
  }

  {
    policy::ScopedManagementServiceOverrideForTesting platform_override(
        policy::ManagementServiceFactory::GetForPlatform(),
        policy::EnterpriseManagementAuthority::DOMAIN_LOCAL);
    mojom::ActionResultPtr result =
        RunExecuteJsTool("window.scriptRan = true; 'ran'");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kToolUnknown);
    EXPECT_EQ(false, content::EvalJs(web_contents(), "!!window.scriptRan",
                                     content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                                     ISOLATED_WORLD_ID_ACTOR));
  }
}

// Even if `TimeOfUseValidation()` passed before the profile became managed,
// `Invoke()` re-checks and refuses to run the script.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsEnterpriseDisabledTest,
                       ManagedAfterTimeOfUseValidationBlocksInvoke) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  base::UnguessableToken document_id =
      optimization_guide::DocumentIdentifierUserData::
          GetOrCreateForCurrentDocument(main_frame())
              ->token();
  ExecuteJsToolHost host(actor_task().id(), actor_task().GetExecutionEngine(),
                         ActorSurfaceHandle::From(active_tab()->GetHandle()),
                         document_id, "window.scriptRan = true;",
                         /*timeout_ms=*/5000);
  mojom::ActionResultPtr validation_result =
      host.TimeOfUseValidation(/*last_observation=*/nullptr);
  ASSERT_TRUE(validation_result);
  ASSERT_EQ(validation_result->code, mojom::ActionResultCode::kOk);

  policy::ScopedManagementServiceOverrideForTesting profile_override(
      policy::ManagementServiceFactory::GetForProfile(
          Profile::FromBrowserContext(web_contents()->GetBrowserContext())),
      policy::EnterpriseManagementAuthority::CLOUD);

  base::test::TestFuture<mojom::ActionResultPtr> invoke_result;
  host.Invoke(invoke_result.GetCallback());
  ASSERT_TRUE(invoke_result.Get());
  EXPECT_EQ(invoke_result.Get()->code, mojom::ActionResultCode::kToolUnknown);
  EXPECT_EQ(false, content::EvalJs(web_contents(), "!!window.scriptRan",
                                   content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                                   ISOLATED_WORLD_ID_ACTOR));
}

class ActorToolsExecuteJsEnterpriseDisabledDialogTest
    : public ActorToolsExecuteJsEnterpriseDisabledTest {
 public:
  ActorToolsExecuteJsEnterpriseDisabledDialogTest() {
    dialog_features_.InitAndEnableFeature(kActorInterceptJavaScriptDialogs);
  }

 private:
  base::test::ScopedFeatureList dialog_features_;
};

// If the profile becomes managed while a script is in flight, `OnToolInvoked()`
// withholds the script's response and clears any JavaScript dialogs intercepted
// before the transition.
IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsEnterpriseDisabledDialogTest,
                       ManagedWhileScriptRunningWithholdsResultAndDialogs) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));

  content::TitleWatcher title_watcher(web_contents(), u"waiting");
  ActResultFuture result;
  actor_task().Act(ToRequestList(MakeRequest("new Promise(resolve => {"
                                             "  window.alert('before-managed');"
                                             "  window.settle = resolve;"
                                             "  document.title = 'waiting';"
                                             "})",
                                             /*timeout_ms=*/kMaxTimeoutMs)),
                   result.GetCallback());
  ASSERT_EQ(title_watcher.WaitAndGetTitle(), u"waiting");
  // `window.alert()` is a sync IPC that blocks until `RunJavaScriptDialog()`
  // buffers and resolves it; confirm the interceptor attached before flipping
  // management.
  ASSERT_NE(JavaScriptDialogInterceptor::FromWebContents(web_contents()),
            nullptr);

  policy::ScopedManagementServiceOverrideForTesting profile_override(
      policy::ManagementServiceFactory::GetForProfile(
          Profile::FromBrowserContext(web_contents()->GetBrowserContext())),
      policy::EnterpriseManagementAuthority::CLOUD);

  ASSERT_TRUE(content::ExecJs(web_contents(), "window.settle('withheld');",
                              content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                              ISOLATED_WORLD_ID_ACTOR));

  const auto& action_results = result.Get();
  ASSERT_EQ(action_results.size(), 1u);
  const mojom::ActionResultPtr& action_result =
      action_results[0].tool_result.deprecated_action_result();
  ASSERT_TRUE(action_result);
  EXPECT_EQ(action_result->code, mojom::ActionResultCode::kToolUnknown);
  EXPECT_FALSE(action_result->execute_js_response);
  EXPECT_TRUE(action_results[0].javascript_dialogs.empty());
}

class ActorToolsExecuteJsEnterpriseEnabledTest
    : public ActorToolsExecuteJsTest {
 public:
  ActorToolsExecuteJsEnterpriseEnabledTest() {
    features_.InitAndEnableFeature(kActorExecuteJsForEnterprise);
  }

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(ActorToolsExecuteJsEnterpriseEnabledTest,
                       AllowedOnManagedProfile) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GetTestPageUrl()));
  policy::ScopedManagementServiceOverrideForTesting profile_override(
      policy::ManagementServiceFactory::GetForProfile(
          Profile::FromBrowserContext(web_contents()->GetBrowserContext())),
      policy::EnterpriseManagementAuthority::CLOUD);

  mojom::ActionResultPtr result = RunExecuteJsTool("2 + 2");
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(GetResponse(*result), "4");
}

}  // namespace actor
