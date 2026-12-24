// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_frame_host_manager.h"
#include "content/browser/renderer_host/script_tools/script_tool_continuation_manager.h"
#include "content/browser/renderer_host/script_tools/script_tool_document_user_data.h"
#include "content/browser/site_instance_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/script_tool_continuation.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "content/public/test/render_frame_host_test_support.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/shell/browser/shell.h"
#include "content/test/content_browser_test_utils_internal.h"
#include "mojo/public/cpp/test_support/fake_message_dispatch_context.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/content_extraction/script_tools.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {

namespace {

using ReadyState = RenderFrameHost::ScriptToolsReadyState;
using Notification = std::pair<RenderFrameHost*, ReadyState>;

// Records each `ScriptToolsReadyStateChanged()` call, with the frame's state
// at the time.
class ScriptToolsReadyObserver : public WebContentsObserver {
 public:
  explicit ScriptToolsReadyObserver(WebContents* web_contents)
      : WebContentsObserver(web_contents) {}

  void ScriptToolsReadyStateChanged(RenderFrameHost* rfh) override {
    notifications_.emplace_back(rfh, rfh->GetScriptToolsReadyState());
  }

  const std::vector<Notification>& notifications() const {
    return notifications_;
  }

  void ClearNotifications() { notifications_.clear(); }

 private:
  std::vector<Notification> notifications_;
};

}  // namespace

class ScriptToolUserDataBrowserTest : public ContentBrowserTest {
 public:
  ScriptToolUserDataBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(blink::features::kWebMCP);
  }

  void SetUpOnMainThread() override {
    ContentBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    // Note: 127.0.0.1 is a secure context, as `document.modelContext` requires.
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(
        NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ContentBrowserTest::SetUpCommandLine(command_line);
    // For `window.toolManager`.
    command_line->AppendSwitchASCII(switches::kEnableBlinkFeatures,
                                    "WebMCPv2,DeclarativeWebMCP");
  }

  WebContents* web_contents() { return shell()->web_contents(); }

  RenderFrameHost* main_rfh() { return web_contents()->GetPrimaryMainFrame(); }

  // Puts the main document in the tools waiting state.
  [[nodiscard]] bool MarkScriptToolsWaiting() {
    return ExecJs(web_contents(), R"(
        window.toolsReady = new Promise(resolve => {
          window.resolveToolsReady = resolve;
        });
        document.modelContext.waitForToolsUntil(window.toolsReady);
    )") && WaitForScriptToolsReadyState(ReadyState::kWaiting);
  }

  // Returns once the main frame has reached `state`.
  [[nodiscard]] bool WaitForScriptToolsReadyState(ReadyState state) {
    return base::test::RunUntil(
        [&]() { return main_rfh()->GetScriptToolsReadyState() == state; });
  }

  // Appends a subframe with the `allow` attribute to the main frame and waits
  // for its initial navigation to commit.
  [[nodiscard]] bool AddToolsSubframe(std::string_view id,
                                      const GURL& url,
                                      std::string_view allow = "") {
    TestNavigationObserver observer(web_contents());
    if (!ExecJs(main_rfh(), JsReplace(R"(
        const iframe = document.createElement('iframe');
        iframe.id = $1;
        iframe.allow = $3;
        iframe.src = $2;
        document.body.appendChild(iframe);
    )",
                                      id, url, allow))) {
      return false;
    }
    observer.Wait();
    return true;
  }

  // Appends a subframe with the `allow` and `sandbox` attributes to `parent`,
  // waits for its initial navigation to commit, and returns it.
  RenderFrameHost* AddNestedSubframe(RenderFrameHost* parent,
                                     const GURL& url,
                                     std::string_view allow,
                                     std::string_view sandbox = "") {
    TestNavigationObserver observer(web_contents());
    if (!ExecJs(parent, JsReplace(R"(
        const iframe = document.createElement('iframe');
        iframe.allow = $2;
        if ($3) {
          iframe.sandbox = $3;
        }
        iframe.src = $1;
        document.body.appendChild(iframe);
    )",
                                  url, allow, sandbox))) {
      return nullptr;
    }
    observer.Wait();
    size_t child_count = static_cast<RenderFrameHostImpl*>(parent)
                             ->frame_tree_node()
                             ->child_count();
    CHECK_GT(child_count, 0u);
    return ChildFrameAt(parent, child_count - 1);
  }

  // Registers a tool named `name` in `rfh` from script, and waits for the
  // browser to register it. The tool has natural language properties if
  // `natural_language` is true. `exposed_to` and `composition_under_ancestors`
  // are passed as the tool's `exposedToOrigins` and
  // `composedUnderAncestorOrigins`.
  [[nodiscard]] bool RegisterToolFromScript(
      RenderFrameHost* rfh,
      std::string_view name,
      bool natural_language = true,
      const std::vector<url::Origin>& exposed_to = {},
      const std::vector<std::string>& composition_under_ancestors = {}) {
    base::DictValue options;
    {
      base::ListValue exposed_to_list;
      for (const url::Origin& origin : exposed_to) {
        exposed_to_list.Append(origin.Serialize());
      }
      base::ListValue composition_list;
      for (const std::string& entry : composition_under_ancestors) {
        composition_list.Append(entry);
      }
      options.Set("exposedToOrigins", std::move(exposed_to_list));
      options.Set("composedUnderAncestorOrigins", std::move(composition_list));
    }
    if (natural_language) {
      return ExecJs(rfh, JsReplace(R"(
          window.toolManager.registerTool({
            ...$2,
            name: $1,
            execute: () => {},
            naturalLanguageProperties: {
              description: $1,
              inputSchema: {type: 'object'},
              outputSchema: {type: 'object'},
            },
          });
      )",
                                   name, std::as_const(options)));
    }
    return ExecJs(rfh, JsReplace(R"(
        window.toolManager.registerTool({...$2, name: $1, execute: () => {}});
    )",
                                 name, std::as_const(options)));
  }

  // Queries `GetScriptTools()` for `rfh` synchronously.
  std::vector<blink::mojom::ExposedScriptToolPtr> GetScriptTools(
      RenderFrameHost* rfh,
      const std::vector<url::Origin>& from_origins) {
    base::test::TestFuture<std::vector<blink::mojom::ExposedScriptToolPtr>>
        tools_future;
    ScriptToolDocumentUserData::GetOrCreateForCurrentDocument(rfh)
        ->GetScriptTools(from_origins, tools_future.GetCallback());
    return tools_future.Take();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Ensures that a frame reports the expected ready states across document load
// and `waitForToolsUntil()` promises.
IN_PROC_BROWSER_TEST_F(ScriptToolUserDataBrowserTest, ReadyStateTransitions) {
  EXPECT_FALSE(ScriptToolDocumentUserData::GetForCurrentDocument(main_rfh()));
  EXPECT_EQ(main_rfh()->GetScriptToolsReadyState(), ReadyState::kReady);

  ScriptToolsReadyObserver observer(web_contents());
  ASSERT_TRUE(MarkScriptToolsWaiting());
  ASSERT_TRUE(ExecJs(web_contents(), "window.resolveToolsReady()"));
  ASSERT_TRUE(WaitForScriptToolsReadyState(ReadyState::kReady));
  EXPECT_THAT(
      observer.notifications(),
      testing::ElementsAre(Notification(main_rfh(), ReadyState::kWaiting),
                           Notification(main_rfh(), ReadyState::kReady)));

  // Navigating the frame transitions through `kLoading` to `kReady` at
  // DOMContentLoaded.
  observer.ClearNotifications();
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title2.html")));
  EXPECT_THAT(
      observer.notifications(),
      testing::ElementsAre(Notification(main_rfh(), ReadyState::kLoading),
                           Notification(main_rfh(), ReadyState::kReady)));
}

// Ensures that a document replacement (`javascript:` URL) and `document.open()`
// update the ready state when promises are pending or settled.
// Note: `RenderFrameHost::IsDOMContentLoaded()` is not reset in the browser on
// `javascript:` document replacement or `document.open()`, so the state does
// not transition back through `kLoading` in those cases.
// TODO(crbug.com/555173199): Fix this once the spec resolves on the document
// lifecycle to wait for.
IN_PROC_BROWSER_TEST_F(ScriptToolUserDataBrowserTest,
                       ReplacementDocumentAndDocumentOpen) {
  ASSERT_TRUE(MarkScriptToolsWaiting());
  ScriptToolsReadyObserver observer(web_contents());

  ASSERT_TRUE(
      ExecJs(web_contents(),
             "location.href = 'javascript:\"<title>replaced</title>\"'"));
  ASSERT_TRUE(WaitForScriptToolsReadyState(ReadyState::kReady));
  EXPECT_EQ("replaced", EvalJs(web_contents(), "document.title"));
  EXPECT_THAT(observer.notifications(), testing::ElementsAre(Notification(
                                            main_rfh(), ReadyState::kReady)));

  observer.ClearNotifications();
  ASSERT_TRUE(ExecJs(web_contents(), R"(
      document.open();
      window.toolsReady = new Promise(resolve => {
        window.resolveToolsReady = resolve;
      });
      document.modelContext.waitForToolsUntil(window.toolsReady);
  )"));
  ASSERT_TRUE(WaitForScriptToolsReadyState(ReadyState::kWaiting));
  ASSERT_TRUE(ExecJs(web_contents(), "window.resolveToolsReady()"));
  ASSERT_TRUE(WaitForScriptToolsReadyState(ReadyState::kReady));
  EXPECT_THAT(
      observer.notifications(),
      testing::ElementsAre(Notification(main_rfh(), ReadyState::kWaiting),
                           Notification(main_rfh(), ReadyState::kReady)));
}

// Ensures that a promise created in another document still settles when
// resolved after that document's frame is removed.
IN_PROC_BROWSER_TEST_F(ScriptToolUserDataBrowserTest,
                       PromiseFromRemovedDocumentResolvedAfterRemoval) {
  RenderFrameHost* child =
      CreateSubframe(static_cast<WebContentsImpl*>(web_contents()), "child",
                     embedded_test_server()->GetURL("/title1.html"),
                     /*wait_for_navigation=*/true);
  ASSERT_TRUE(child);

  // Test a cross-document promise that resolves normally (`a`) and one that
  // resolves after the child frame is removed (`b`).
  ASSERT_TRUE(ExecJs(child, R"(
      window.a = Promise.withResolvers();
      window.b = Promise.withResolvers();
      parent.document.modelContext.waitForToolsUntil(window.a.promise);
      parent.document.modelContext.waitForToolsUntil(window.b.promise);
      window.a.resolve();
  )"));
  ASSERT_TRUE(WaitForScriptToolsReadyState(ReadyState::kWaiting));

  ASSERT_TRUE(ExecJs(web_contents(), R"(
      const iframe = document.getElementById('child');
      const resolveB = iframe.contentWindow.b.resolve;
      iframe.remove();
      resolveB();
  )"));
  ASSERT_TRUE(WaitForScriptToolsReadyState(ReadyState::kReady));
}

// Ensures that a promise waiting on a timer in a removed document never
// settles, leaving the parent document's tools in the waiting state.
IN_PROC_BROWSER_TEST_F(ScriptToolUserDataBrowserTest,
                       TimerPromiseFromRemovedDocumentNeverSettles) {
  RenderFrameHost* child =
      CreateSubframe(static_cast<WebContentsImpl*>(web_contents()), "child",
                     embedded_test_server()->GetURL("/title1.html"),
                     /*wait_for_navigation=*/true);
  ASSERT_TRUE(child);

  // Schedule a 0ms timer in the child frame and immediately remove the child
  // frame in the same turn, then wait for a 0ms timer in the parent frame so
  // any non-cancelled timer task would have already run.
  ASSERT_TRUE(ExecJs(web_contents(), R"(
      const iframe = document.getElementById('child');
      const w = iframe.contentWindow;
      document.modelContext.waitForToolsUntil(
          new w.Promise(resolve => w.setTimeout(resolve, 0)));
      iframe.remove();
  )"));
  ASSERT_TRUE(WaitForScriptToolsReadyState(ReadyState::kWaiting));

  ASSERT_TRUE(ExecJs(web_contents(),
                     "new Promise(resolve => window.setTimeout(resolve, 0))"));
  EXPECT_EQ(main_rfh()->GetScriptToolsReadyState(), ReadyState::kWaiting);
}

// Ensures that a crashed renderer reports the correct state.
IN_PROC_BROWSER_TEST_F(ScriptToolUserDataBrowserTest, CrashedRenderer) {
  ASSERT_TRUE(MarkScriptToolsWaiting());

  ScopedAllowRendererCrashes allow_renderer_crashes(web_contents());
  RenderProcessHost* process = main_rfh()->GetProcess();
  RenderProcessHostWatcher crash_observer(
      process, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  process->Shutdown(0);
  crash_observer.Wait();

  EXPECT_TRUE(ScriptToolDocumentUserData::GetForCurrentDocument(main_rfh()));
  EXPECT_EQ(main_rfh()->GetScriptToolsReadyState(), ReadyState::kNoRenderer);
}

namespace {

std::vector<std::string> GetScriptToolNamesForHostedAgents(
    RenderFrameHost* rfh) {
  std::vector<std::string> names;
  for (const auto& tool : rfh->GetScriptToolsForHostedAgents()) {
    names.push_back(tool->name);
  }
  return names;
}

}  // namespace

// `GetScriptToolsForHostedAgents()` returns only the tools with natural
// language properties.
IN_PROC_BROWSER_TEST_F(
    ScriptToolUserDataBrowserTest,
    ScriptToolsForHostedAgentsHaveNaturalLanguageProperties) {
  EXPECT_THAT(GetScriptToolNamesForHostedAgents(main_rfh()),
              testing::IsEmpty());

  ASSERT_TRUE(RegisterToolFromScript(main_rfh(), "first"));
  ASSERT_TRUE(RegisterToolFromScript(main_rfh(), "no_nlp",
                                     /*natural_language=*/false));
  ASSERT_TRUE(RegisterToolFromScript(main_rfh(), "second"));

  EXPECT_THAT(GetScriptToolNamesForHostedAgents(main_rfh()),
              testing::UnorderedElementsAre("first", "second"));
}

// The outermost main frame's tools aren't returned if its own
// `Permissions-Policy` header disables `tool-composition`.
IN_PROC_BROWSER_TEST_F(
    ScriptToolUserDataBrowserTest,
    ScriptToolsForHostedAgentsMainFrameRequiresToolComposition) {
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL(
                   "/set-header?Permissions-Policy: tool-composition%3D()")));
  ASSERT_FALSE(main_rfh()->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kToolComposition));

  ASSERT_TRUE(RegisterToolFromScript(main_rfh(), "main_frame_tool"));
  EXPECT_THAT(GetScriptToolNamesForHostedAgents(main_rfh()),
              testing::IsEmpty());
}

// `GetScriptToolsForHostedAgents()` only returns a frame's tools if the frame
// has the `tool-composition` permissions policy, which is enabled for
// same-origin frames by default.
IN_PROC_BROWSER_TEST_F(ScriptToolUserDataBrowserTest,
                       ScriptToolsForHostedAgentsRequireToolComposition) {
  const GURL same_origin_url = embedded_test_server()->GetURL("/title1.html");
  // `localhost` is cross-origin with the main frame's `127.0.0.1`, and both are
  // secure contexts, as WebMCP requires.
  const GURL cross_origin_url =
      embedded_test_server()->GetURL("localhost", "/title1.html");
  ASSERT_TRUE(AddToolsSubframe("same_origin", same_origin_url));
  ASSERT_TRUE(AddToolsSubframe("same_origin_opted_out", same_origin_url,
                               "tool-composition 'none'"));
  ASSERT_TRUE(AddToolsSubframe("cross_origin", cross_origin_url));
  ASSERT_TRUE(AddToolsSubframe("cross_origin_opted_in", cross_origin_url,
                               "tool-composition"));

  const std::vector<std::pair<std::string, bool>> expectations = {
      {"same_origin", true},
      {"same_origin_opted_out", false},
      {"cross_origin", false},
      {"cross_origin_opted_in", true},
  };
  for (size_t i = 0; i < expectations.size(); ++i) {
    const auto& [name, exposed] = expectations[i];
    SCOPED_TRACE(name);
    RenderFrameHost* subframe = ChildFrameAt(main_rfh(), i);
    ASSERT_TRUE(subframe);
    EXPECT_EQ(subframe->IsFeatureEnabled(
                  network::mojom::PermissionsPolicyFeature::kToolComposition),
              exposed);
    // Allow composition under any ancestors, so that only the permissions
    // policy matters here.
    ASSERT_TRUE(RegisterToolFromScript(subframe, name,
                                       /*natural_language=*/true,
                                       /*exposed_to=*/{},
                                       /*composition_under_ancestors=*/{"*"}));
    if (exposed) {
      EXPECT_THAT(GetScriptToolNamesForHostedAgents(subframe),
                  testing::ElementsAre(name));
    } else {
      EXPECT_THAT(GetScriptToolNamesForHostedAgents(subframe),
                  testing::IsEmpty());
    }
  }
}

// Without `composedUnderAncestorOrigins`, a subframe's tools are only returned
// if every ancestor is same-origin with it.
IN_PROC_BROWSER_TEST_F(
    ScriptToolUserDataBrowserTest,
    ScriptToolsForHostedAgentsCompositionUnderAncestorsDefault) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_https_test_server().GetURL("a.com", "/title1.html")));
  ASSERT_TRUE(AddToolsSubframe(
      "same_origin",
      embedded_https_test_server().GetURL("a.com", "/title1.html")));
  ASSERT_TRUE(AddToolsSubframe(
      "cross_origin",
      embedded_https_test_server().GetURL("b.com", "/title1.html"),
      "tool-composition"));
  RenderFrameHost* same_origin = ChildFrameAt(main_rfh(), 0);
  RenderFrameHost* cross_origin = ChildFrameAt(main_rfh(), 1);
  ASSERT_TRUE(same_origin);
  ASSERT_TRUE(cross_origin);

  ASSERT_TRUE(RegisterToolFromScript(same_origin, "tool"));
  ASSERT_TRUE(RegisterToolFromScript(cross_origin, "tool"));
  EXPECT_THAT(GetScriptToolNamesForHostedAgents(same_origin),
              testing::ElementsAre("tool"));
  EXPECT_THAT(GetScriptToolNamesForHostedAgents(cross_origin),
              testing::IsEmpty());
}

// With `composedUnderAncestorOrigins: ['*']`, a cross-origin subframe's tools
// are returned.
IN_PROC_BROWSER_TEST_F(ScriptToolUserDataBrowserTest,
                       ScriptToolsForHostedAgentsCompositionUnderAnyAncestor) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_https_test_server().GetURL("a.com", "/title1.html")));
  ASSERT_TRUE(AddToolsSubframe(
      "cross_origin",
      embedded_https_test_server().GetURL("b.com", "/title1.html"),
      "tool-composition"));
  RenderFrameHost* cross_origin = ChildFrameAt(main_rfh(), 0);
  ASSERT_TRUE(cross_origin);

  ASSERT_TRUE(RegisterToolFromScript(cross_origin, "any_ancestor",
                                     /*natural_language=*/true,
                                     /*exposed_to=*/{},
                                     /*composition_under_ancestors=*/{"*"}));
  EXPECT_THAT(GetScriptToolNamesForHostedAgents(cross_origin),
              testing::ElementsAre("any_ancestor"));
}

// In a subframe two levels deep, `composedUnderAncestorOrigins` must allow
// every ancestor, not only the parent.
IN_PROC_BROWSER_TEST_F(ScriptToolUserDataBrowserTest,
                       ScriptToolsForHostedAgentsCompositionUnderAllAncestors) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_https_test_server().GetURL("a.com", "/title1.html")));
  ASSERT_TRUE(AddToolsSubframe(
      "child", embedded_https_test_server().GetURL("b.com", "/title1.html"),
      "tool-composition"));
  RenderFrameHost* child = ChildFrameAt(main_rfh(), 0);
  ASSERT_TRUE(child);

  TestNavigationObserver observer(web_contents());
  ASSERT_TRUE(ExecJs(child, JsReplace(R"(
      const iframe = document.createElement('iframe');
      iframe.allow = 'tool-composition';
      iframe.src = $1;
      document.body.appendChild(iframe);
  )",
                                      embedded_https_test_server().GetURL(
                                          "c.com", "/title1.html"))));
  observer.Wait();
  RenderFrameHost* grandchild = ChildFrameAt(child, 0);
  ASSERT_TRUE(grandchild);
  ASSERT_TRUE(grandchild->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kToolComposition));

  const std::string main_origin =
      main_rfh()->GetLastCommittedOrigin().Serialize();
  const std::string child_origin = child->GetLastCommittedOrigin().Serialize();
  ASSERT_TRUE(RegisterToolFromScript(
      grandchild, "parent_only", /*natural_language=*/true, /*exposed_to=*/{},
      /*composition_under_ancestors=*/{child_origin}));
  ASSERT_TRUE(RegisterToolFromScript(
      grandchild, "all_ancestors", /*natural_language=*/true,
      /*exposed_to=*/{},
      /*composition_under_ancestors=*/{main_origin, child_origin}));
  EXPECT_THAT(GetScriptToolNamesForHostedAgents(grandchild),
              testing::ElementsAre("all_ancestors"));
}

// By default, a subframe that is same-origin with the main frame but not with
// its parent doesn't expose its tools: every ancestor must be same-origin.
// Listing the parent's origin exposes them.
IN_PROC_BROWSER_TEST_F(ScriptToolUserDataBrowserTest,
                       ScriptToolsForHostedAgentsCompositionUnderAncestorsABA) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_https_test_server().GetURL("a.com", "/title1.html")));
  RenderFrameHost* child = AddNestedSubframe(
      main_rfh(), embedded_https_test_server().GetURL("b.com", "/title1.html"),
      "tool-composition");
  ASSERT_TRUE(child);
  RenderFrameHost* grandchild = AddNestedSubframe(
      child, embedded_https_test_server().GetURL("a.com", "/title1.html"),
      "tool-composition");
  ASSERT_TRUE(grandchild);

  ASSERT_TRUE(RegisterToolFromScript(grandchild, "default"));
  ASSERT_TRUE(RegisterToolFromScript(
      grandchild, "parent_origin", /*natural_language=*/true,
      /*exposed_to=*/{},
      /*composition_under_ancestors=*/
      {child->GetLastCommittedOrigin().Serialize()}));
  EXPECT_THAT(GetScriptToolNamesForHostedAgents(grandchild),
              testing::ElementsAre("parent_origin"));
}

// A sandboxed subframe has an opaque origin, so it's never same-origin with its
// ancestors, and it must list them to expose its tools.
IN_PROC_BROWSER_TEST_F(
    ScriptToolUserDataBrowserTest,
    ScriptToolsForHostedAgentsCompositionUnderAncestorsOpaque) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_https_test_server().GetURL("a.com", "/title1.html")));
  RenderFrameHost* sandboxed = AddNestedSubframe(
      main_rfh(), embedded_https_test_server().GetURL("a.com", "/title1.html"),
      "tool-composition *", "allow-scripts");
  ASSERT_TRUE(sandboxed);
  ASSERT_TRUE(sandboxed->GetLastCommittedOrigin().opaque());
  ASSERT_TRUE(sandboxed->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kToolComposition));

  ASSERT_TRUE(RegisterToolFromScript(sandboxed, "default"));
  ASSERT_TRUE(RegisterToolFromScript(
      sandboxed, "main_origin", /*natural_language=*/true, /*exposed_to=*/{},
      /*composition_under_ancestors=*/
      {main_rfh()->GetLastCommittedOrigin().Serialize()}));
  EXPECT_THAT(GetScriptToolNamesForHostedAgents(sandboxed),
              testing::ElementsAre("main_origin"));
}

// Declarative tools can't set `composedUnderAncestorOrigins`, so like
// `document.modelContext` tools, they can be composed under any ancestor.
IN_PROC_BROWSER_TEST_F(ScriptToolUserDataBrowserTest,
                       ScriptToolsForHostedAgentsDeclarativeToolAnyAncestor) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_https_test_server().GetURL("a.com", "/title1.html")));
  RenderFrameHost* cross_origin = AddNestedSubframe(
      main_rfh(), embedded_https_test_server().GetURL("b.com", "/title1.html"),
      "tool-composition");
  ASSERT_TRUE(cross_origin);

  ASSERT_TRUE(ExecJs(cross_origin, R"(
      const form = document.createElement('form');
      form.setAttribute('toolname', 'declarative_tool');
      form.setAttribute('tooldescription', 'A declarative tool');
      document.body.appendChild(form);
  )"));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetScriptToolNamesForHostedAgents(cross_origin) ==
           std::vector<std::string>{"declarative_tool"};
  }));
}

class ScriptToolUserDataFeatureDisabledBrowserTest : public ContentBrowserTest {
 public:
  ScriptToolUserDataFeatureDisabledBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{blink::features::kWebMCP,
                               blink::features::kWebMCPv2});
  }

  void SetUpOnMainThread() override {
    ContentBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Ensures that a frame reports a bad message if it updates its script tools
// ready state while WebMCP is disabled.
IN_PROC_BROWSER_TEST_F(ScriptToolUserDataFeatureDisabledBrowserTest,
                       SetScriptToolsReadyIsBadMessage) {
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  RenderFrameHost* main_rfh = shell()->web_contents()->GetPrimaryMainFrame();

  mojo::FakeMessageDispatchContext fake_dispatch_context;
  mojo::test::BadMessageObserver bad_message_observer;
  ScriptToolDocumentUserData::GetOrCreateForCurrentDocument(main_rfh)
      ->SetScriptToolsReady(false);
  EXPECT_EQ(bad_message_observer.WaitForBadMessage(), "WebMCP is not enabled.");
}

class ScriptToolContinuationManagerBrowserTest : public ContentBrowserTest {
 public:
  ScriptToolContinuationManagerBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {blink::features::kWebMCP, blink::features::kWebMCPContinuations}, {});
  }

  void SetUpOnMainThread() override {
    ContentBrowserTest::SetUpOnMainThread();
    // Note: 127.0.0.1 is a secure context, as `document.modelContext` requires.
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(
        NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  }

  RenderFrameHost& main_rfh() {
    return *shell()->web_contents()->GetPrimaryMainFrame();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Destroying the registration of a browser-initiated tool execution unregisters
// it, so the target document can no longer request a continuation token for it.
IN_PROC_BROWSER_TEST_F(ScriptToolContinuationManagerBrowserTest,
                       DestroyingRegistrationUnregistersExecution) {
  const blink::ToolInvocationToken registered_id;
  const blink::ToolInvocationToken unregistered_id;
  base::test::TestFuture<void> token_created;
  std::unique_ptr<ScriptToolExecutionRegistration> registration =
      RegisterExternalScriptToolExecution(main_rfh(), registered_id, "tool",
                                          "{}", token_created.GetCallback());
  RegisterExternalScriptToolExecution(main_rfh(), unregistered_id, "tool", "{}",
                                      base::DoNothing())
      .reset();

  auto* manager =
      ScriptToolContinuationManager::GetForRenderFrameHost(main_rfh());
  ASSERT_TRUE(manager);
  EXPECT_FALSE(manager->RequestContinuationToken(main_rfh(), unregistered_id));
  std::optional<blink::ContinuationToken> token =
      manager->RequestContinuationToken(main_rfh(), registered_id);
  ASSERT_TRUE(token);
  EXPECT_TRUE(token_created.IsReady());
}

// Destroying the registration after the target document requested a
// continuation token detaches the caller from the continuation, but leaves the
// token redeemable.
IN_PROC_BROWSER_TEST_F(ScriptToolContinuationManagerBrowserTest,
                       DestroyingRegistrationDetachesContinuation) {
  const blink::ToolInvocationToken invocation_id;
  std::unique_ptr<ScriptToolExecutionRegistration> registration =
      RegisterExternalScriptToolExecution(main_rfh(), invocation_id, "tool",
                                          "{}", base::DoNothing());
  auto* manager =
      ScriptToolContinuationManager::GetForRenderFrameHost(main_rfh());
  ASSERT_TRUE(manager);
  std::optional<blink::ContinuationToken> token =
      manager->RequestContinuationToken(main_rfh(), invocation_id);
  ASSERT_TRUE(token);
  registration->WaitForContinuation(base::DoNothing());

  registration.reset();
  EXPECT_EQ(manager->GetContinuationToken(invocation_id), token);
}

class ScriptToolContinuationManagerBackForwardCacheBrowserTest
    : public ScriptToolContinuationManagerBrowserTest {
 public:
  ScriptToolContinuationManagerBackForwardCacheBrowserTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        GetDefaultEnabledBackForwardCacheFeaturesForTesting(),
        GetDefaultDisabledBackForwardCacheFeaturesForTesting());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// A browser-initiated execution isn't registered for a document that isn't
// active, because it can't request a continuation token, and no registration
// is returned.
IN_PROC_BROWSER_TEST_F(ScriptToolContinuationManagerBackForwardCacheBrowserTest,
                       RegistrationSkippedForInactiveDocument) {
  RenderFrameHostWrapper cached_rfh(&main_rfh());
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title2.html")));
  ASSERT_TRUE(cached_rfh->IsInLifecycleState(
      RenderFrameHost::LifecycleState::kInBackForwardCache));

  EXPECT_FALSE(RegisterExternalScriptToolExecution(
      *cached_rfh.get(), blink::ToolInvocationToken(), "tool", "{}",
      base::DoNothing()));
  EXPECT_FALSE(
      ScriptToolContinuationManager::GetForRenderFrameHost(main_rfh()));
}

class ScriptToolUserDataBackForwardCacheBrowserTest
    : public ScriptToolUserDataBrowserTest {
 public:
  ScriptToolUserDataBackForwardCacheBrowserTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        GetDefaultEnabledBackForwardCacheFeaturesForTesting(),
        GetDefaultDisabledBackForwardCacheFeaturesForTesting());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Regression test for crbug.com/594617065: calling `GetScriptTools()` on a
// document in the back-forward cache must not crash when its
// `SiteInstanceGroup` differs from the active main frame's.
IN_PROC_BROWSER_TEST_F(ScriptToolUserDataBackForwardCacheBrowserTest,
                       GetScriptToolsInBackForwardCache) {
  ASSERT_TRUE(ExecJs(main_rfh(), R"(
      document.modelContext.registerTool({
        name: 'test_tool',
        description: 'test tool',
        execute: () => {},
      });
  )"));
  auto* cached_user_data =
      ScriptToolDocumentUserData::GetForCurrentDocument(main_rfh());
  ASSERT_TRUE(cached_user_data);
  ASSERT_FALSE(cached_user_data->script_tools_.empty());

  RenderFrameHostWrapper cached_rfh(main_rfh());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("localhost", "/title2.html")));
  ASSERT_TRUE(cached_rfh->IsInLifecycleState(
      RenderFrameHost::LifecycleState::kInBackForwardCache));
  ASSERT_NE(
      static_cast<SiteInstanceImpl*>(cached_rfh->GetSiteInstance())->group(),
      static_cast<SiteInstanceImpl*>(main_rfh()->GetSiteInstance())->group());

  base::test::TestFuture<std::vector<blink::mojom::ExposedScriptToolPtr>>
      tools_future;
  cached_user_data->GetScriptTools({}, tools_future.GetCallback());
  EXPECT_TRUE(tools_future.Take().empty());
}

// Regression test for crbug.com/594617065: calling `GetScriptTools()` on an
// active main frame must skip unloading cross-origin subframes whose proxies
// have already been reset.
IN_PROC_BROWSER_TEST_F(ScriptToolUserDataBrowserTest,
                       GetScriptToolsSkipsPendingDeletionSubframe) {
  // Use HTTPS, since `window.toolManager` requires a secure context.
  ASSERT_TRUE(embedded_https_test_server().Start());
  GURL main_url = embedded_https_test_server().GetURL("a.com", "/title1.html");
  GURL child_url = embedded_https_test_server().GetURL("b.com", "/title1.html");
  IsolateOriginsForTesting(embedded_test_server(), web_contents(),
                           {url::Origin::Create(child_url)});
  ASSERT_TRUE(NavigateToURL(shell(), main_url));
  ASSERT_TRUE(AddToolsSubframe("child", child_url));

  RenderFrameHostWrapper child_rfh(ChildFrameAt(main_rfh(), 0));
  ASSERT_TRUE(child_rfh.get());
  ASSERT_NE(
      static_cast<SiteInstanceImpl*>(child_rfh->GetSiteInstance())->group(),
      static_cast<SiteInstanceImpl*>(main_rfh()->GetSiteInstance())->group());

  const url::Origin child_origin = child_rfh->GetLastCommittedOrigin();
  ASSERT_TRUE(RegisterToolFromScript(child_rfh.get(), "child_tool",
                                     /*natural_language=*/true,
                                     {main_rfh()->GetLastCommittedOrigin()}));

  EXPECT_EQ(GetScriptTools(main_rfh(), {child_origin}).size(), 1u);

  auto* child_rfh_impl = static_cast<RenderFrameHostImpl*>(child_rfh.get());
  child_rfh_impl->SetSubframeUnloadTimeoutForTesting(base::Days(7));
  LeaveInPendingDeletionState(child_rfh.get());
  ASSERT_TRUE(ExecJs(main_rfh(), "document.getElementById('child').remove()"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return child_rfh.get() && child_rfh_impl->IsPendingDeletion();
  }));
  ASSERT_TRUE(child_rfh.get());
  ASSERT_FALSE(
      child_rfh_impl->frame_tree_node()
          ->render_manager()
          ->GetFrameTokenForSiteInstanceGroup(
              static_cast<SiteInstanceImpl*>(main_rfh()->GetSiteInstance())
                  ->group())
          .has_value());

  EXPECT_TRUE(GetScriptTools(main_rfh(), {child_origin}).empty());
}

// Regression test for crbug.com/594617065: calling `GetScriptTools()` on an
// active subframe must skip an active cross-site sibling that has no proxy in
// the caller's `SiteInstanceGroup` (for example, when `UnloadOldFrame` skipped
// proxy creation for a crashed frame and the group later recovered).
IN_PROC_BROWSER_TEST_F(ScriptToolUserDataBrowserTest,
                       GetScriptToolsSkipsActiveSiblingWithoutProxy) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  GURL a_url = embedded_https_test_server().GetURL("a.com", "/title1.html");
  GURL b_url = embedded_https_test_server().GetURL("b.com", "/title1.html");
  GURL c_url = embedded_https_test_server().GetURL("c.com", "/title1.html");
  IsolateOriginsForTesting(
      embedded_test_server(), web_contents(),
      {url::Origin::Create(b_url), url::Origin::Create(c_url)});
  ASSERT_TRUE(NavigateToURL(shell(), a_url));

  for (const char* id : {"child1", "child2"}) {
    ASSERT_TRUE(AddToolsSubframe(id, b_url));
  }

  RenderFrameHost* initial_child1 = ChildFrameAt(main_rfh(), 0);
  RenderFrameHost* initial_child2 = ChildFrameAt(main_rfh(), 1);
  ASSERT_TRUE(initial_child1);
  ASSERT_TRUE(initial_child2);
  ASSERT_EQ(static_cast<SiteInstanceImpl*>(initial_child1->GetSiteInstance())
                ->group(),
            static_cast<SiteInstanceImpl*>(initial_child2->GetSiteInstance())
                ->group());

  // Crash the shared `b.com` process so neither subframe is live.
  {
    ScopedAllowRendererCrashes allow_renderer_crashes(web_contents());
    RenderProcessHost* crashed_process = initial_child1->GetProcess();
    RenderProcessHostWatcher crash_observer(
        crashed_process, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
    crashed_process->Shutdown(0);
    crash_observer.Wait();
  }
  ASSERT_FALSE(initial_child1->IsRenderFrameLive());
  ASSERT_FALSE(initial_child2->IsRenderFrameLive());

  // Recover `child2` in `b.com`, then navigate the still-crashed `child1`
  // cross-site to `c.com`. Because `child1`'s old `RenderFrameHost` is not
  // live, `UnloadOldFrame` skips creating a replacement proxy in `b.com`.
  ASSERT_TRUE(NavigateIframeToURL(web_contents(), "child2", b_url));
  ASSERT_TRUE(NavigateIframeToURL(web_contents(), "child1", c_url));

  RenderFrameHost* child1 = ChildFrameAt(main_rfh(), 0);
  RenderFrameHost* child2 = ChildFrameAt(main_rfh(), 1);
  ASSERT_TRUE(child1);
  ASSERT_TRUE(child2);
  ASSERT_TRUE(child1->IsActive());
  ASSERT_TRUE(child2->IsActive());
  ASSERT_TRUE(child1->IsRenderFrameLive());
  ASSERT_TRUE(child2->IsRenderFrameLive());

  SiteInstanceGroup* child2_group =
      static_cast<SiteInstanceImpl*>(child2->GetSiteInstance())->group();
  ASSERT_FALSE(static_cast<RenderFrameHostImpl*>(child1)
                   ->frame_tree_node()
                   ->render_manager()
                   ->GetFrameTokenForSiteInstanceGroup(child2_group)
                   .has_value());

  ASSERT_TRUE(RegisterToolFromScript(child1, "sibling_tool",
                                     /*natural_language=*/true,
                                     {child2->GetLastCommittedOrigin()}));

  EXPECT_TRUE(
      GetScriptTools(child2, {child1->GetLastCommittedOrigin()}).empty());
}

}  // namespace content
