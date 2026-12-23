// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/script_tools/tool_source_manager.h"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/content_extraction/script_tools.mojom-blink.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/renderer/core/frame/frame.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/frame/web_remote_frame_impl.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"

namespace blink {

class ToolSourceManagerTest : public SimTest {
 protected:
  static constexpr int32_t kIsolatedWorldId = 1;

  void SetUp() override {
    SimTest::SetUp();
    GetDocument().GetSettings()->SetWebSecurityEnabled(true);
    SimRequest main_resource("https://example.com/", "text/html");
    LoadURL("https://example.com/");
    main_resource.Complete("<body></body>");
    test::RunPendingTasks();
  }

  // Runs `script` in the main frame, then runs the posted tasks (e.g. sending
  // the observed frames to the browser and delivering updates).
  void Run(const char* script) {
    MainFrame().ExecuteScript(WebScriptSource(WebString::FromUtf8(script)));
    test::RunPendingTasks();
  }

  int EvalInt(const char* script, int32_t world_id = 0) {
    v8::HandleScope handle_scope(Window().GetIsolate());
    WebScriptSource source(WebString::FromUtf8(script));
    v8::Local<v8::Value> value =
        world_id ? MainFrame().ExecuteScriptInIsolatedWorldAndReturnValue(
                       world_id, source, BackForwardCacheAware::kAllow)
                 : MainFrame().ExecuteScriptAndReturnValue(source);
    EXPECT_FALSE(value.IsEmpty()) << script;
    EXPECT_TRUE(value.IsEmpty() || value->IsInt32()) << script;
    return value.IsEmpty() || !value->IsInt32()
               ? -1
               : value.As<v8::Int32>()->Value();
  }

  std::string EvalString(const char* script) {
    v8::Isolate* isolate = Window().GetIsolate();
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Value> value = MainFrame().ExecuteScriptAndReturnValue(
        WebScriptSource(WebString::FromUtf8(script)));
    EXPECT_TRUE(!value.IsEmpty() && value->IsString()) << script;
    if (value.IsEmpty() || !value->IsString()) {
      return "";
    }
    return *v8::String::Utf8Value(isolate, value);
  }

  ToolSourceManager& GetManager() { return ToolSourceManager::From(Window()); }

  // The observed frames last sent to the browser.
  static std::set<FrameToken> ObservedFrames(const ToolSourceManager& manager) {
    std::set<FrameToken> result;
    for (const FrameToken& token : manager.observed_frame_tokens_) {
      result.insert(token);
    }
    return result;
  }
  std::set<FrameToken> ObservedFrames() { return ObservedFrames(GetManager()); }

  // The number of times the observed frames were sent to the browser.
  static int SentCount(const ToolSourceManager& manager) {
    return manager.observed_frame_tokens_sent_count_for_testing_;
  }
  int SentCount() { return SentCount(GetManager()); }

  FrameToken MainToken() { return GetDocument().GetFrame()->GetFrameToken(); }

  // Adds `<iframe id=child>` (about:blank, same origin) to the main document.
  void AddChild() {
    Run(R"(
      const child = document.createElement('iframe');
      child.id = 'child';
      document.body.appendChild(child);
    )");
  }
  WebFrame* ChildWebFrame() { return MainFrame().FirstChild(); }
  FrameToken ChildToken() {
    return WebFrame::ToCoreFrame(*ChildWebFrame())->GetFrameToken();
  }

  // Sends the tools of the frame with `frame`, owned by the frame with
  // `tool_owner` (`frame` by default), and runs the posted tasks unless
  // `run_tasks` is false. Each tool is given by its document's origin, e.g.
  // "https://a.test", and named after it, e.g. "a.test". A tool given as
  // "bad:<URL>" has an input schema that can't be parsed, so that it can't be
  // created; its origin is the one of <URL>.
  void SendTools(const FrameToken& frame,
                 const std::vector<std::string>& tools,
                 bool run_tasks = true,
                 std::optional<FrameToken> tool_owner = std::nullopt) {
    SendTools(GetManager(), frame, tools, run_tasks, tool_owner);
  }

  void SendTools(ToolSourceManager& manager,
                 const FrameToken& frame,
                 const std::vector<std::string>& tools,
                 bool run_tasks = true,
                 std::optional<FrameToken> tool_owner = std::nullopt) {
    Vector<mojom::blink::ExposedScriptToolPtr> exposed_tools;
    for (const std::string& spec : tools) {
      const bool bad = spec.starts_with("bad:");
      const std::string url = bad ? spec.substr(sizeof("bad:") - 1) : spec;
      auto tool = mojom::blink::ScriptTool::New();
      tool->tool_id = tool_ids_.try_emplace(spec).first->second;
      tool->name = String(url.substr(sizeof("https://") - 1));
      tool->natural_language_properties =
          mojom::blink::NaturalLanguageProperties::New();
      tool->natural_language_properties->description = "A tool";
      if (bad) {
        tool->natural_language_properties->input_schema = "{";
      }
      exposed_tools.push_back(mojom::blink::ExposedScriptTool::New(
          std::move(tool), tool_owner.value_or(frame),
          SecurityOrigin::CreateFromString(String(url))));
    }
    manager.OnObservedFrameToolsChanged(frame, std::move(exposed_tools));
    if (run_tasks) {
      test::RunPendingTasks();
    }
  }

  // Stable tool IDs, by the strings that `SendTools()` takes.
  std::map<std::string, ScriptToolToken> tool_ids_;

  ScopedWebMCPForTest scoped_webmcp_{true};
  ScopedWebMCPv2ForTest scoped_webmcp_v2_{true};
};

// Test that the observed frames are only sent when the set of observed frames
// changes, not when another ToolSource of the same frame is created with other
// options, or when a ToolSource is aborted while another one observes the same
// frame.
TEST_F(ToolSourceManagerTest, UpdatesObservedFramesOnlyWhenSetChanges) {
  AddChild();
  Run(R"(
    window.ca = new AbortController();
    window.a = new ToolSource(window, {
      fromOrigins: ['https://b.test'],
      signal: ca.signal,
    });
  )");
  ASSERT_EQ(1, SentCount());
  EXPECT_EQ(ObservedFrames(), std::set<FrameToken>{MainToken()});

  Run(R"(
    window.cb = new AbortController();
    window.b = new ToolSource(window, {
      fromOrigins: ['https://c.test'],
      signal: cb.signal,
    });
  )");
  EXPECT_EQ(1, SentCount());

  Run("ca.abort();");
  EXPECT_EQ(1, SentCount());

  Run("new ToolSource(child.contentWindow, {signal: AbortSignal.abort()});");
  EXPECT_EQ(1, SentCount());
  EXPECT_EQ(ObservedFrames(), std::set<FrameToken>{MainToken()});

  Run(R"(
    window.cc = new AbortController();
    window.c = new ToolSource(child.contentWindow, {signal: cc.signal});
  )");
  ASSERT_EQ(2, SentCount());
  EXPECT_EQ(ObservedFrames(),
            (std::set<FrameToken>{MainToken(), ChildToken()}));

  Run("cc.abort();");
  ASSERT_EQ(3, SentCount());
  EXPECT_EQ(ObservedFrames(), std::set<FrameToken>{MainToken()});

  Run("cb.abort();");
  ASSERT_EQ(4, SentCount());
  EXPECT_TRUE(ObservedFrames().empty());
}

// Test that the observed frames are sent to the browser once, from a task,
// however many times they change before it runs.
TEST_F(ToolSourceManagerTest, SendsObservedFramesFromTask) {
  AddChild();
  MainFrame().ExecuteScript(WebScriptSource(R"(
    window.a = new ToolSource(window);
    window.b = new ToolSource(child.contentWindow);
    const cc = new AbortController();
    window.c = new ToolSource(child.contentWindow, {signal: cc.signal});
    cc.abort();
  )"));
  EXPECT_EQ(0, SentCount());

  test::RunPendingTasks();
  EXPECT_EQ(1, SentCount());
  EXPECT_EQ(ObservedFrames(),
            (std::set<FrameToken>{MainToken(), ChildToken()}));
}

// Test that `GetCurrentTools()` returns the tools last received for an
// observed frame, and none once no ToolSource observes the frame.
TEST_F(ToolSourceManagerTest, GetCurrentTools) {
  Run(R"(
    window.ca = new AbortController();
    window.a = new ToolSource(window, {signal: ca.signal});
  )");
  ASSERT_EQ(1, SentCount());
  EXPECT_TRUE(GetManager().GetCurrentTools(MainToken()).empty());

  SendTools(MainToken(), {"https://example.com"});
  ASSERT_EQ(1u, GetManager().GetCurrentTools(MainToken()).size());
  EXPECT_EQ("example.com",
            GetManager().GetCurrentTools(MainToken())[0]->tool->name);

  Run("ca.abort();");
  EXPECT_EQ(2, SentCount());
  EXPECT_TRUE(GetManager().GetCurrentTools(MainToken()).empty());
}

// Creates a ToolSource of the main window at window.a, with the given options,
// that records the names of its tools in `window.updates` on each `change`.
std::string CreateObserverA(const char* options = "{}") {
  return std::string(R"(
    window.updates = [];
    window.a = new ToolSource(window, )") +
         options + R"();
    a.onchange = () => updates.push(a.tools.map(tool => tool.name).join());
  )";
}

// Test that `tools` always starts empty, also when the manager already has the
// tools of the frame, in which case they're set from a task, with `change`.
TEST_F(ToolSourceManagerTest, StartsEmptyThenGetsKnownTools) {
  // `a` makes the manager track the main frame, and the manager receives the
  // frame's tools, which `a` gets synchronously.
  Run(CreateObserverA().c_str());
  ASSERT_EQ(1, SentCount());
  SendTools(MainToken(), {"https://example.com"});
  ASSERT_EQ("example.com", EvalString("updates.join(';')"));

  // `b` tracks the same frame, which the manager already has the tools of.
  // Its `tools` start empty regardless, and are set from a task.
  MainFrame().ExecuteScript(WebScriptSource(R"(
    window.b_updates = [];
    window.b = new ToolSource(window);
    b.onchange = () => b_updates.push(b.tools.map(tool => tool.name).join());
  )"));
  EXPECT_EQ(0, EvalInt("b.tools.length"));
  EXPECT_EQ(0, EvalInt("b_updates.length"));

  test::RunPendingTasks();
  EXPECT_EQ("example.com", EvalString("b_updates.join(';')"));
  // The frame was already tracked, so nothing more was sent to the browser.
  EXPECT_EQ(1, SentCount());
}

// Test that `change` doesn't fire when the tools of the frame are received but
// none is visible, since `tools` doesn't change.
TEST_F(ToolSourceManagerTest, NoChangeForNoTools) {
  Run(CreateObserverA().c_str());
  SendTools(MainToken(), {});
  EXPECT_EQ(0, EvalInt("updates.length"));

  // Also from the manager's known tools, for a new ToolSource.
  Run(R"(
    window.b_updates = 0;
    window.b = new ToolSource(window);
    b.onchange = () => ++b_updates;
  )");
  EXPECT_EQ(0, EvalInt("b_updates"));
  EXPECT_EQ(0, EvalInt("b.tools.length"));
}

// Test that only the tools of the document's origin and of `fromOrigins` are
// visible, and that `change` only fires when the visible tools change.
TEST_F(ToolSourceManagerTest, FromOriginsFilter) {
  Run(CreateObserverA("{fromOrigins: ['https://b.test']}").c_str());
  Run(R"(
    window.c_updates = [];
    window.c = new ToolSource(window);
    c.onchange = () => c_updates.push(c.tools.map(tool => tool.name).join());
  )");
  SendTools(MainToken(),
            {"https://example.com", "https://b.test", "https://c.test"});
  EXPECT_EQ("b.test,example.com", EvalString("updates.join(';')"));
  EXPECT_EQ("example.com", EvalString("c_updates.join(';')"));

  // A new tool that neither can see doesn't fire `change`.
  SendTools(MainToken(), {"https://example.com", "https://b.test",
                          "https://c.test", "https://d.test"});
  EXPECT_EQ("b.test,example.com", EvalString("updates.join(';')"));
  EXPECT_EQ("example.com", EvalString("c_updates.join(';')"));

  // The same tools again don't fire `change`.
  SendTools(MainToken(), {"https://example.com", "https://b.test",
                          "https://c.test", "https://d.test"});
  EXPECT_EQ("b.test,example.com", EvalString("updates.join(';')"));

  SendTools(MainToken(), {"https://b.test"});
  EXPECT_EQ("b.test,example.com;b.test", EvalString("updates.join(';')"));
  EXPECT_EQ("example.com;", EvalString("c_updates.join(';')"));
}

// Test that `tools` is sorted by name in ascending code-unit order, and that
// receiving the same tools in a different order doesn't fire `change`.
TEST_F(ToolSourceManagerTest, ToolsSortedByName) {
  Run(CreateObserverA().c_str());
  SendTools(MainToken(), {"https://example.com/z", "https://example.com/a",
                          "https://example.com/_", "https://example.com/B",
                          "https://example.com/0", "https://example.com/.",
                          "https://example.com/-"});
  EXPECT_EQ(
      "example.com/-,example.com/.,example.com/0,example.com/B,"
      "example.com/_,example.com/a,example.com/z",
      EvalString("updates.join(';')"));

  // Receiving the same tools in a different order doesn't fire `change`.
  SendTools(MainToken(), {"https://example.com/-", "https://example.com/z",
                          "https://example.com/.", "https://example.com/_",
                          "https://example.com/a", "https://example.com/0",
                          "https://example.com/B"});
  EXPECT_EQ(1, EvalInt("updates.length"));
}

// Test that a tool that can't be created doesn't make every update of the
// frame's tools fire `change`.
TEST_F(ToolSourceManagerTest, UncreatableToolDoesNotCauseRepeatedChange) {
  Run(CreateObserverA().c_str());
  SendTools(MainToken(), {"https://example.com", "bad:https://example.com/b"});
  EXPECT_EQ("example.com", EvalString("updates.join(';')"));

  SendTools(MainToken(), {"https://example.com", "bad:https://example.com/b"});
  EXPECT_EQ("example.com", EvalString("updates.join(';')"));

  // A tool that can't be created only matters for the visible tools: `tools`
  // doesn't change when it goes away.
  SendTools(MainToken(), {"https://example.com"});
  EXPECT_EQ("example.com", EvalString("updates.join(';')"));

  SendTools(MainToken(), {"bad:https://example.com/b"});
  EXPECT_EQ("example.com;", EvalString("updates.join(';')"));
}

// Test that aborting `signal` empties `tools` synchronously and fires `change`
// from a task, after the signal's `abort` event, and only if `tools` wasn't
// empty.
TEST_F(ToolSourceManagerTest, AbortEmptiesToolsAndQueuesChange) {
  Run(R"(
    window.events = [];
    window.ca = new AbortController();
    window.a = new ToolSource(window, {signal: ca.signal});
    a.onchange = () => events.push(`change:${a.tools.length}`);
    ca.signal.onabort = () => events.push(`abort:${a.tools.length}`);
  )");
  SendTools(MainToken(), {"https://example.com"});
  ASSERT_EQ("change:1", EvalString("events.join()"));

  MainFrame().ExecuteScript(WebScriptSource("ca.abort();"));
  EXPECT_EQ(0, EvalInt("a.tools.length"));
  EXPECT_EQ("change:1,abort:0", EvalString("events.join()"));
  test::RunPendingTasks();
  EXPECT_EQ("change:1,abort:0,change:0", EvalString("events.join()"));

  // No `change` when aborted with no tools.
  Run(R"(
    window.b_updates = 0;
    window.cb = new AbortController();
    window.b = new ToolSource(window, {signal: cb.signal});
    b.onchange = () => ++b_updates;
    cb.abort();
  )");
  EXPECT_EQ(0, EvalInt("b_updates"));
}

// Test that the discard of the source browsing context empties `tools`
// synchronously and fires `change` from a task.
TEST_F(ToolSourceManagerTest, DiscardEmptiesToolsAndQueuesChange) {
  AddChild();
  Run(R"(
    window.updates = [];
    window.a = new ToolSource(child.contentWindow);
    a.onchange = () => updates.push(a.tools.length);
  )");
  SendTools(ChildToken(), {"https://example.com"});
  ASSERT_EQ("1", EvalString("updates.join()"));

  MainFrame().ExecuteScript(WebScriptSource("child.remove();"));
  EXPECT_EQ(0, EvalInt("a.tools.length"));
  EXPECT_EQ("1", EvalString("updates.join()"));
  test::RunPendingTasks();
  EXPECT_EQ("1,0", EvalString("updates.join()"));
}

// Test that a ToolSource that stopped tracking its source more than once (here
// aborted, then its source browsing context is discarded) only fires `change`
// once.
TEST_F(ToolSourceManagerTest, StopsOnce) {
  AddChild();
  Run(R"(
    window.updates = 0;
    window.ca = new AbortController();
    window.a = new ToolSource(child.contentWindow, {signal: ca.signal});
    a.onchange = () => ++updates;
  )");
  SendTools(ChildToken(), {"https://example.com"});
  ASSERT_EQ(1, EvalInt("updates"));

  MainFrame().ExecuteScript(WebScriptSource("ca.abort(); child.remove();"));
  test::RunPendingTasks();
  EXPECT_EQ(2, EvalInt("updates"));
}

// Test that ToolSources in different worlds share the observed frame, and that
// each gets `Tool`s created in its own world and the window of its own world as
// `source`, including in the final empty update once the frame is removed.
TEST_F(ToolSourceManagerTest, WorldsShareObservedFrame) {
  AddChild();
  // Each update is stored as the number of tools, or -1 if `source` isn't the
  // observed window or a tool isn't a `Tool` of this world.
  constexpr char kObserveChild[] = R"(
    window.child_window = document.getElementById('child').contentWindow;
    window.updates = [];
    window.a = new ToolSource(child_window);
    a.onchange = () => updates.push(
        a.source === child_window && a.tools.every(tool => tool instanceof Tool)
            ? a.tools.length : -1);
  )";
  Run(kObserveChild);
  ASSERT_EQ(1, SentCount());
  MainFrame().ExecuteScriptInIsolatedWorld(
      kIsolatedWorldId, WebScriptSource(WebString::FromUtf8(kObserveChild)),
      BackForwardCacheAware::kAllow);
  test::RunPendingTasks();
  EXPECT_EQ(1, SentCount());
  EXPECT_EQ(ObservedFrames(), std::set<FrameToken>{ChildToken()});

  SendTools(ChildToken(), {"https://example.com"});
  for (int32_t world_id : {0, kIsolatedWorldId}) {
    ASSERT_EQ(1, EvalInt("updates.length", world_id)) << world_id;
    EXPECT_EQ(1, EvalInt("updates[0]", world_id)) << world_id;
  }

  Run("child.remove();");
  for (int32_t world_id : {0, kIsolatedWorldId}) {
    ASSERT_EQ(2, EvalInt("updates.length", world_id)) << world_id;
    EXPECT_EQ(0, EvalInt("updates[1]", world_id)) << world_id;
  }
}

// Test that when the frame behind an observed window is swapped from a
// LocalFrame to a RemoteFrame, the new frame's token is sent from a task. The
// tools of the old token are dropped, along with notifications for it, so they
// aren't associated with the new frame. The ToolSource gets an update once the
// tools of the new token differ from its `tools`.
TEST_F(ToolSourceManagerTest, SwapLocalToRemoteDropsOldTokenNotifications) {
  AddChild();
  Run(R"(
    window.updates = [];
    window.a = new ToolSource(child.contentWindow,
                              {fromOrigins: ['https://b.test']});
    a.onchange = () => updates.push(a.tools.map(tool => tool.name).join());
  )");
  const FrameToken local_token = ChildToken();
  ASSERT_EQ(ObservedFrames(), std::set<FrameToken>{local_token});
  SendTools(local_token, {"https://example.com"});
  ASSERT_EQ("example.com", EvalString("updates.join(';')"));

  frame_test_helpers::SwapRemoteFrame(ChildWebFrame(),
                                      frame_test_helpers::CreateRemote());
  const FrameToken remote_token = ChildToken();
  ASSERT_NE(local_token, remote_token);
  EXPECT_EQ(1, SentCount());
  // A notification for the old token that was in flight.
  SendTools(local_token, {"https://example.com", "https://b.test"},
            /*run_tasks=*/false);

  test::RunPendingTasks();
  EXPECT_EQ(2, SentCount());
  EXPECT_EQ(ObservedFrames(), std::set<FrameToken>{remote_token});
  EXPECT_TRUE(GetManager().GetCurrentTools(local_token).empty());
  EXPECT_EQ("example.com", EvalString("updates.join(';')"));

  SendTools(remote_token, {"https://example.com"});
  EXPECT_EQ("example.com", EvalString("updates.join(';')"));
  SendTools(remote_token, {"https://example.com", "https://b.test"});
  EXPECT_EQ("example.com;b.test,example.com", EvalString("updates.join(';')"));
}

// Test that a ToolSource created after a swap, before the tools of the new
// frame are known, starts with no tools and gets them once they're received.
TEST_F(ToolSourceManagerTest, NewSourceAfterSwapWaitsForNewTools) {
  AddChild();
  Run(R"(
    window.child_window = child.contentWindow;
    window.a = new ToolSource(child_window);
  )");
  SendTools(ChildToken(), {"https://example.com"});
  frame_test_helpers::SwapRemoteFrame(ChildWebFrame(),
                                      frame_test_helpers::CreateRemote());
  const FrameToken remote_token = ChildToken();
  test::RunPendingTasks();

  Run(R"(
    window.b_sources = [];
    window.b = new ToolSource(child_window);
    b.onchange = () => b_sources.push(b.source);
  )");
  EXPECT_EQ(0, EvalInt("b.tools.length"));

  SendTools(remote_token, {"https://example.com"});
  ASSERT_EQ(1, EvalInt("b_sources.length"));
  EXPECT_EQ(1, EvalInt("Number(b_sources[0] === child_window)"));
  EXPECT_EQ(1, EvalInt("b.tools.length"));
}

// Test that when the frame behind an observed window is swapped from a
// RemoteFrame to a LocalFrame, the new frame's token is sent from a task.
TEST_F(ToolSourceManagerTest, SwapRemoteToLocal) {
  AddChild();
  Run("window.a = new ToolSource(child.contentWindow);");
  frame_test_helpers::SwapRemoteFrame(ChildWebFrame(),
                                      frame_test_helpers::CreateRemote());
  test::RunPendingTasks();
  const FrameToken remote_token = ChildToken();
  ASSERT_EQ(2, SentCount());
  ASSERT_EQ(ObservedFrames(), std::set<FrameToken>{remote_token});

  WebLocalFrameImpl* web_local_frame =
      WebViewHelper().CreateProvisional(*ChildWebFrame());
  ASSERT_TRUE(
      frame_test_helpers::SwapLocalFrame(ChildWebFrame(), web_local_frame));
  const FrameToken new_local_token = ChildToken();
  ASSERT_NE(remote_token, new_local_token);
  EXPECT_EQ(2, SentCount());
  test::RunPendingTasks();
  EXPECT_EQ(3, SentCount());
  EXPECT_EQ(ObservedFrames(), std::set<FrameToken>{new_local_token});
}

// Test that a ToolSource whose frame is removed after a swap, before the tools
// of the new frame are known, gets the final empty update.
TEST_F(ToolSourceManagerTest, EmptyUpdateIfRemovedBeforeToolsOfNewFrame) {
  AddChild();
  // Each update is stored as the number of tools, or -1 if `source` isn't the
  // observed window.
  Run(R"(
    window.child_window = child.contentWindow;
    window.updates = [];
    window.a = new ToolSource(child_window);
    a.onchange = () => updates.push(
        a.source === child_window ? a.tools.length : -1);
  )");
  ASSERT_EQ(1, SentCount());
  SendTools(ChildToken(), {"https://example.com"});
  ASSERT_EQ(1, EvalInt("updates.length"));

  frame_test_helpers::SwapRemoteFrame(ChildWebFrame(),
                                      frame_test_helpers::CreateRemote());
  test::RunPendingTasks();
  ASSERT_EQ(2, SentCount());
  Run("child.remove();");
  ASSERT_EQ(2, EvalInt("updates.length"));
  EXPECT_EQ(0, EvalInt("updates[1]"));
  EXPECT_TRUE(ObservedFrames().empty());
}

// Test that the observed frames aren't updated once the ToolSource's document
// is detached, e.g. when it observes its own window, which is removed.
TEST_F(ToolSourceManagerTest, NoObservedFramesUpdateAfterDocumentDetached) {
  AddChild();
  Persistent<ToolSourceManager> child_manager = &ToolSourceManager::From(
      *To<LocalFrame>(WebFrame::ToCoreFrame(*ChildWebFrame()))->DomWindow());
  ChildWebFrame()->ToWebLocalFrame()->ExecuteScript(
      WebScriptSource("window.a = new ToolSource(window);"));
  test::RunPendingTasks();
  ASSERT_EQ(1, SentCount(*child_manager));

  Run("child.remove();");
  EXPECT_EQ(1, SentCount(*child_manager));
}

// Test that when a window is reused for a new document (the initial empty
// document replaced by the first navigation), which `OnDidInstallNewDocument()`
// reports, the tools received for the previous document are dropped: the
// browser tracks observed frames per document, so a ToolSource created in the
// new document must not start with them. (The window reuse itself is covered by
// tool-source-initial-about-blank.tentative.https.html.)
TEST_F(ToolSourceManagerTest, DropsReceivedToolsWhenWindowIsReused) {
  Run(CreateObserverA().c_str());
  SendTools(MainToken(), {"https://example.com"});
  ASSERT_EQ("example.com", EvalString("updates.join(';')"));
  ASSERT_EQ(1u, GetManager().GetCurrentTools(MainToken()).size());

  GetManager().OnDidInstallNewDocument();
  EXPECT_TRUE(GetManager().GetCurrentTools(MainToken()).empty());
  // A ToolSource created in the new document starts without tools, and only
  // gets them once the browser answers for the new document.
  Run(R"(
    window.b_updates = 0;
    window.b = new ToolSource(window);
    b.onchange = () => ++b_updates;
  )");
  EXPECT_EQ(0, EvalInt("b.tools.length"));
  EXPECT_EQ(0, EvalInt("b_updates"));
  // The observed frames were sent again for the new document.
  EXPECT_EQ(2, SentCount());
  // `a` keeps its tools until then.
  EXPECT_EQ(1, EvalInt("a.tools.length"));
}

// Test that a ToolSource that script doesn't reference is kept alive while it
// has a `change` listener.
TEST_F(ToolSourceManagerTest, KeptAliveWithChangeListener) {
  Run(R"(
    window.updates = 0;
    new ToolSource(window).onchange = () => ++updates;
  )");
  ASSERT_EQ(1, SentCount());
  ThreadState::Current()->CollectAllGarbageForTesting();

  SendTools(MainToken(), {"https://example.com"});
  EXPECT_EQ(1, EvalInt("updates"));
  EXPECT_EQ(1, SentCount());
}

// Test that a ToolSource that script doesn't reference, and that has a
// `change` listener, is kept alive until the cleanup for the discard of its
// source browsing context, which runs in a task and fires `change`.
TEST_F(ToolSourceManagerTest, KeptAliveForDiscardCleanup) {
  AddChild();
  Run(R"(
    window.updates = 0;
    new ToolSource(child.contentWindow).onchange = () => ++updates;
  )");
  SendTools(ChildToken(), {"https://example.com"});
  ASSERT_EQ(1, EvalInt("updates"));

  MainFrame().ExecuteScript(WebScriptSource("child.remove();"));
  ThreadState::Current()->CollectAllGarbageForTesting();
  test::RunPendingTasks();
  EXPECT_EQ(2, EvalInt("updates"));
}

// Test that the frame of a collected ToolSource is no longer observed once the
// observed frames are next sent.
TEST_F(ToolSourceManagerTest, CollectedToolSourceDroppedOnNextUpdate) {
  AddChild();
  Run("new ToolSource(child.contentWindow);");
  ASSERT_EQ(ObservedFrames(), std::set<FrameToken>{ChildToken()});
  ThreadState::Current()->CollectAllGarbageForTesting();

  Run("child.remove(); window.b = new ToolSource(window);");
  EXPECT_EQ(2, SentCount());
  EXPECT_EQ(ObservedFrames(), std::set<FrameToken>{MainToken()});
}

// Test that the tools of the frame of a discarded source browsing context
// received before the posted cleanup runs are ignored.
TEST_F(ToolSourceManagerTest, NotificationAfterDetachIgnored) {
  AddChild();
  Run(R"(
    window.updates = [];
    window.a = new ToolSource(child.contentWindow);
    a.onchange = () => updates.push(a.tools.length);
  )");
  const FrameToken child_token = ChildToken();
  SendTools(child_token, {"https://example.com"});
  ASSERT_EQ("1", EvalString("updates.join()"));

  MainFrame().ExecuteScript(WebScriptSource("child.remove();"));
  // The tools are owned by a frame that still exists, so that they can be
  // created.
  SendTools(child_token, {"https://example.com", "https://example.com/2"},
            /*run_tasks=*/false, /*tool_owner=*/MainToken());
  test::RunPendingTasks();
  EXPECT_EQ("1,0", EvalString("updates.join()"));
}

// Test that the ToolSources tracking a frame get `change` in the order in
// which they were created, also after a swap.
TEST_F(ToolSourceManagerTest, ChangeInCreationOrder) {
  AddChild();
  Run(R"(
    window.order = [];
    window.sources = [];
    for (let i = 0; i < 10; ++i) {
      const toolSource = new ToolSource(child.contentWindow);
      toolSource.onchange = () => order.push(i);
      sources.push(toolSource);
    }
  )");
  SendTools(ChildToken(), {"https://example.com"});
  EXPECT_EQ("0,1,2,3,4,5,6,7,8,9", EvalString("order.join()"));

  Run("order = [];");
  frame_test_helpers::SwapRemoteFrame(ChildWebFrame(),
                                      frame_test_helpers::CreateRemote());
  test::RunPendingTasks();
  SendTools(ChildToken(), {"https://example.com", "https://example.com/2"},
            /*run_tasks=*/true, /*tool_owner=*/MainToken());
  EXPECT_EQ("0,1,2,3,4,5,6,7,8,9", EvalString("order.join()"));
}

}  // namespace blink
