// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <deque>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_writer.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/values_test_util.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_permissions_manager.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/devtools/devtools_window_testing.h"
#include "chrome/browser/extensions/api/driver/driver_api_test_base.h"
#include "chrome/common/chrome_features.h"
#include "components/javascript_dialogs/tab_modal_dialog_manager.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace extensions {

namespace {

// An extension drives the browser with a BiDi session over a runtime.Port, from
// synchronous connect() through session.end.
IN_PROC_BROWSER_TEST_F(DriverApiTest, Session) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);

  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  EXPECT_EQ(Evaluate(*extension,
                     "JSON.stringify({name: ports[0].name, "
                     "hasSender: ports[0].sender !== undefined})"),
            R"({"name":"","hasSender":false})");

  // Posting immediately after synchronous connect() works even while the mapper
  // is still starting.
  base::DictValue status = SendCommand(*extension, 0, "session.status");
  EXPECT_EQ(status.FindBoolByDottedPath("result.ready"), true) << status;
  ASSERT_TRUE(
      Succeeded(SendCommand(*extension, 0, "session.new", kNoCapabilities)));

  // The session sees the tab of the browser, and not the page of the mapper.
  base::DictValue tree = SendCommand(*extension, 0, "browsingContext.getTree");
  const base::ListValue* contexts =
      tree.FindListByDottedPath("result.contexts");
  ASSERT_TRUE(contexts) << tree;
  EXPECT_EQ(contexts->size(), 1u);

  // The session opens a tab in the browser and navigates it.
  base::DictValue created =
      SendCommand(*extension, 0, "browsingContext.create", R"({"type":"tab"})");
  std::optional<std::string_view> context =
      created.FindStrByDottedPath("result.context");
  ASSERT_TRUE(context) << created;
  const GURL url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_EQ(GetPageCount(url), 0u);
  base::DictValue navigate_params;
  navigate_params.Set("context", *context);
  navigate_params.Set("url", url.spec());
  navigate_params.Set("wait", "complete");
  EXPECT_TRUE(Succeeded(SendCommand(*extension, 0, "browsingContext.navigate",
                                    *base::WriteJson(navigate_params))));
  EXPECT_EQ(GetPageCount(url), 1u);

  // Commands posted back-to-back are answered in order.
  EXPECT_EQ(
      Evaluate(
          *extension,
          base::StrCat(
              {"[", SendMessageExpression(0, Command(101, "session.status")),
               ", ", SendMessageExpression(0, Command(102, "session.status")),
               ", ", SendMessageExpression(0, Command(103, "session.status")),
               "].join()"})),
      "sent,sent,sent");
  for (int id : {101, 102, 103}) {
    base::DictValue response =
        base::test::ParseJsonDict(TakeNext(*extension, 0));
    EXPECT_EQ(response.FindInt("id"), id) << response;
  }

  // Ending the session delivers its response before firing onDisconnect cleanly
  // (without runtime.lastError). The tab created by the session stays open.
  EXPECT_TRUE(Succeeded(SendCommand(*extension, 0, "session.end")));
  EXPECT_EQ(TakeNext(*extension, 0), "disconnected");
  EXPECT_TRUE(WaitForConnectionCount(0));
  EXPECT_EQ(GetPageCount(url), 1u);
  EXPECT_EQ(Send(*extension, 0, Command(104, "session.status")),
            kDisconnectedPortError);
  EXPECT_EQ(CountReceived(*extension, 0), "0");
}

// Valid serializable values that are not BiDi Command objects receive a BiDi
// invalid argument error through onMessage; non-serializable values throw
// synchronously from postMessage().
IN_PROC_BROWSER_TEST_F(DriverApiTest, MessageSerialization) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");

  EXPECT_EQ(Evaluate(*extension,
                     R"((() => {
                          const cyclic = {};
                          cyclic.self = cyclic;
                          return [cyclic, () => {}, 1n].map(v => {
                            try {
                              ports[0].postMessage(v);
                              return 'no-throw';
                            } catch (e) {
                              return e.message;
                            }
                          }).join('|');
                        })())"),
            "Could not serialize message.|Could not serialize message.|"
            "Could not serialize message.");

  for (const char* literal :
       {"null", "123", R"("hello")", "[]", "{}", "undefined"}) {
    SCOPED_TRACE(literal);
    ASSERT_EQ(Send(*extension, 0, literal), "sent");
    base::DictValue response =
        base::test::ParseJsonDict(TakeNext(*extension, 0));
    EXPECT_EQ(GetErrorCode(response), "invalid argument") << response;
  }
}

// The remote end sends events as well as responses through port.onMessage.
IN_PROC_BROWSER_TEST_F(DriverApiTest, Events) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(
      Succeeded(SendCommand(*extension, 0, "session.new", kNoCapabilities)));

  std::map<int, base::DictValue> responses;
  std::set<std::string> event_contexts;
  auto take_next = [&] {
    base::DictValue message =
        base::test::ParseJsonDict(TakeNext(*extension, 0));
    if (std::optional<int> id = message.FindInt("id")) {
      responses[*id] = std::move(message);
      return;
    }
    std::optional<std::string_view> method = message.FindStr("method");
    std::optional<std::string_view> context =
        message.FindStrByDottedPath("params.context");
    ASSERT_TRUE(method && context) << message;
    EXPECT_EQ(*method, "browsingContext.contextCreated");
    event_contexts.emplace(*context);
  };

  const int subscribe_id = ++last_command_id_;
  ASSERT_EQ(Send(*extension, 0,
                 Command(subscribe_id, "session.subscribe",
                         R"({"events":["browsingContext.contextCreated"]})")),
            "sent");
  while (!responses.contains(subscribe_id) && !HasFailure()) {
    take_next();
  }
  ASSERT_TRUE(responses.contains(subscribe_id));
  EXPECT_TRUE(Succeeded(responses[subscribe_id])) << responses[subscribe_id];

  const int create_id = ++last_command_id_;
  ASSERT_EQ(
      Send(*extension, 0,
           Command(create_id, "browsingContext.create", R"({"type":"tab"})")),
      "sent");
  while (!responses.contains(create_id) && !HasFailure()) {
    take_next();
  }
  ASSERT_TRUE(responses.contains(create_id));
  std::optional<std::string_view> context =
      responses[create_id].FindStrByDottedPath("result.context");
  ASSERT_TRUE(context) << responses[create_id];
  const std::string context_id(*context);
  while (!event_contexts.contains(context_id) && !HasFailure()) {
    take_next();
  }
  EXPECT_TRUE(event_contexts.contains(context_id));
}

// port.disconnect() closes its connection without firing onDisconnect, and
// leaves other connections open.
IN_PROC_BROWSER_TEST_F(DriverApiTest, Disconnect) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  EXPECT_EQ(GetConnectionCount(), 0u);
  EXPECT_EQ(GetMapperCount(), 0u);

  EXPECT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  EXPECT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(WaitForConnectionCount(2));

  EXPECT_EQ(Evaluate(*extension, "closeConnection(0)"), "closed");
  EXPECT_TRUE(WaitForConnectionCount(1));

  // The disconnected port throws synchronously on postMessage().
  EXPECT_EQ(Send(*extension, 0, Command(1, "session.status")),
            kDisconnectedPortError);

  // Calling disconnect() again is a no-op and does not affect the other port.
  EXPECT_EQ(Evaluate(*extension, "closeConnection(0)"), "closed");
  EXPECT_EQ(GetConnectionCount(), 1u);
  EXPECT_EQ(GetMapperCount(), 1u);

  // The other connection still works.
  EXPECT_TRUE(Succeeded(SendCommand(*extension, 1, "session.status")));

  EXPECT_EQ(Evaluate(*extension, "closeConnection(1)"), "closed");
  EXPECT_TRUE(WaitForConnectionCount(0));

  // Calling port.disconnect() does not fire onDisconnect on the same port.
  EXPECT_EQ(CountReceived(*extension, 0), "0");
  EXPECT_EQ(CountReceived(*extension, 1), "0");
}

// Messages posted while the mapper is still starting are queued and flushed in
// order once it starts.
IN_PROC_BROWSER_TEST_F(DriverApiTest, PostMessageWhileConnecting) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);

  ScopedMapperNavigationBlocker blocker;
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(WaitForPendingConnectionCount(1));
  ASSERT_EQ(GetMapperCount(), 0u);

  ASSERT_EQ(Send(*extension, 0, Command(11, "session.status")), "sent");
  ASSERT_EQ(Send(*extension, 0, Command(12, "session.new", kNoCapabilities)),
            "sent");
  ASSERT_EQ(GetMapperCount(), 0u);
  ASSERT_EQ(CountReceived(*extension, 0), "0");

  blocker.Resume();

  base::DictValue r1 = base::test::ParseJsonDict(TakeNext(*extension, 0));
  base::DictValue r2 = base::test::ParseJsonDict(TakeNext(*extension, 0));
  EXPECT_EQ(r1.FindInt("id"), 11) << r1;
  EXPECT_TRUE(Succeeded(r1)) << r1;
  EXPECT_EQ(r2.FindInt("id"), 12) << r2;
  EXPECT_TRUE(Succeeded(r2)) << r2;
}

// Disconnecting a port while the mapper is still starting cancels the
// connection without firing onDisconnect and drops queued messages.
IN_PROC_BROWSER_TEST_F(DriverApiTest, DisconnectWhileConnecting) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);

  {
    ScopedMapperNavigationBlocker blocker;
    ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
    ASSERT_TRUE(WaitForPendingConnectionCount(1));
    ASSERT_EQ(GetMapperCount(), 0u);

    ASSERT_EQ(Send(*extension, 0, Command(1, "session.status")), "sent");
    EXPECT_EQ(Evaluate(*extension, "closeConnection(0)"), "closed");
    EXPECT_TRUE(WaitForConnectionCount(0));
    EXPECT_EQ(CountReceived(*extension, 0), "0");
  }

  // The worker can still open a new connection afterward.
  EXPECT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  EXPECT_TRUE(Succeeded(SendCommand(*extension, 1, "session.status")));
  EXPECT_TRUE(WaitForConnectionCount(1));
}

// Two connections of one context are two remote ends. Each port gets only its
// own messages.
IN_PROC_BROWSER_TEST_F(DriverApiTest, TwoConnections) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");

  ASSERT_TRUE(
      Succeeded(SendCommand(*extension, 0, "session.new", kNoCapabilities)));
  EXPECT_TRUE(Succeeded(SendCommand(*extension, 0, "browsingContext.getTree")));
  EXPECT_EQ(GetErrorCode(SendCommand(*extension, 1, "browsingContext.getTree")),
            "invalid session id");
  ASSERT_TRUE(
      Succeeded(SendCommand(*extension, 1, "session.new", kNoCapabilities)));
  EXPECT_TRUE(Succeeded(SendCommand(*extension, 1, "browsingContext.getTree")));

  EXPECT_TRUE(Succeeded(SendCommand(*extension, 0, "session.end")));
  EXPECT_EQ(TakeNext(*extension, 0), "disconnected");
  EXPECT_TRUE(WaitForConnectionCount(1));
  EXPECT_TRUE(Succeeded(SendCommand(*extension, 1, "browsingContext.getTree")));

  EXPECT_EQ(CountReceived(*extension, 0), "0");
  EXPECT_EQ(CountReceived(*extension, 1), "0");
}

// Two extensions have a session each.
IN_PROC_BROWSER_TEST_F(DriverApiTest, TwoExtensions) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  const Extension* other_extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(other_extension);

  for (const Extension* each : {extension, other_extension}) {
    SCOPED_TRACE(each->id());
    ASSERT_EQ(Evaluate(*each, "openAndListen()"), "connected");
    ASSERT_TRUE(
        Succeeded(SendCommand(*each, 0, "session.new", kNoCapabilities)));
    EXPECT_TRUE(Succeeded(SendCommand(*each, 0, "browsingContext.getTree")));
  }

  EXPECT_TRUE(Succeeded(SendCommand(*extension, 0, "session.end")));
  EXPECT_EQ(TakeNext(*extension, 0), "disconnected");
  EXPECT_TRUE(WaitForConnectionCount(1));
  EXPECT_TRUE(
      Succeeded(SendCommand(*other_extension, 0, "browsingContext.getTree")));
  EXPECT_EQ(CountReceived(*extension, 0), "0");
  EXPECT_EQ(CountReceived(*other_extension, 0), "0");
}

// A document of an extension can connect and exchange messages, as its service
// worker can.
IN_PROC_BROWSER_TEST_F(DriverApiTest, ExtensionPage) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);

  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(tab, extension->GetResourceURL("page.html")));

  EXPECT_EQ(content::EvalJs(tab, "openAndListen()"), "connected");
  EXPECT_EQ(content::EvalJs(
                tab, SendMessageExpression(0, Command(1, "session.status"))),
            "sent");
  base::DictValue response = base::test::ParseJsonDict(
      content::EvalJs(tab, "takeNext(0)").ExtractString());
  EXPECT_EQ(response.FindInt("id"), 1) << response;
  EXPECT_TRUE(Succeeded(response)) << response;
  EXPECT_EQ(GetConnectionCount(), 1u);
  EXPECT_EQ(GetMapperCount(), 1u);

  EXPECT_EQ(content::EvalJs(tab, "closeConnection(0)"), "closed");
  EXPECT_TRUE(WaitForConnectionCount(0));
}

// Two extension documents sharing a renderer process only receive messages for
// their own port.
IN_PROC_BROWSER_TEST_F(DriverApiTest, TwoDocumentsEventIsolation) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  const GURL page_url = extension->GetResourceURL("page.html");

  content::WebContents* tab1 = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(tab1, page_url));
  content::RenderFrameHost* frame2 = NavigateToURLInNewTab(page_url);
  ASSERT_TRUE(frame2);
  content::WebContents* tab2 =
      content::WebContents::FromRenderFrameHost(frame2);
  ASSERT_EQ(tab1->GetPrimaryMainFrame()->GetProcess(),
            tab2->GetPrimaryMainFrame()->GetProcess());

  ASSERT_EQ(content::EvalJs(tab1, "openAndListen()"), "connected");
  ASSERT_EQ(content::EvalJs(tab2, "openAndListen()"), "connected");

  ASSERT_EQ(content::EvalJs(
                tab1, SendMessageExpression(0, Command(11, "session.status"))),
            "sent");
  ASSERT_EQ(content::EvalJs(
                tab2, SendMessageExpression(0, Command(22, "session.status"))),
            "sent");

  base::DictValue r1 = base::test::ParseJsonDict(
      content::EvalJs(tab1, "takeNext(0)").ExtractString());
  base::DictValue r2 = base::test::ParseJsonDict(
      content::EvalJs(tab2, "takeNext(0)").ExtractString());
  EXPECT_EQ(r1.FindInt("id"), 11) << r1;
  EXPECT_EQ(r2.FindInt("id"), 22) << r2;
  EXPECT_EQ(content::EvalJs(tab1, "countReceived(0)"), "0");
  EXPECT_EQ(content::EvalJs(tab2, "countReceived(0)"), "0");
}

// Adding an onMessage listener after a command is sent does not stall the port;
// subsequent messages are still delivered. Deterministic verification that
// messages delivered before addListener() are dropped lives in
// DriverHooksDelegateTest.MessagesBeforeListenerAreDropped.
IN_PROC_BROWSER_TEST_F(DriverApiTest, NoListener) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  ASSERT_EQ(Evaluate(*extension, "openConnection()"), "connected");
  ASSERT_TRUE(WaitForConnectionCount(1));

  // Send a command with no listener attached, then add a listener after a
  // round-trip on a second port and wait for a new command's response.
  ASSERT_EQ(Send(*extension, 0, Command(1, "session.status")), "sent");
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(Succeeded(SendCommand(*extension, 1, "session.status")));

  ASSERT_EQ(Evaluate(*extension, "listen(0)"), "listening");
  const int next_id = 2;
  ASSERT_EQ(Send(*extension, 0, Command(next_id, "session.status")), "sent");
  base::DictValue response = base::test::ParseJsonDict(TakeNext(*extension, 0));
  if (response.FindInt("id") == 1) {
    // If mapper 0 was slower than mapper 1, drain response 2.
    response = base::test::ParseJsonDict(TakeNext(*extension, 0));
  }
  EXPECT_EQ(response.FindInt("id"), next_id) << response;
  EXPECT_TRUE(Succeeded(response)) << response;
  EXPECT_EQ(CountReceived(*extension, 0), "0");
}

// Default `session.new` auto-dismisses `alert()`, `confirm()`, and `prompt()`
// before the extension can respond (`confirm()` returns `false`). Passing
// `capabilities.alwaysMatch.unhandledPromptBehavior` with `'ignore'` keeps
// those dialogs open so the extension can resolve them via
// `browsingContext.handleUserPrompt`.
IN_PROC_BROWSER_TEST_F(DriverApiTest, UnhandledPromptBehavior) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);

  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(
      NavigateToURL(tab, embedded_test_server()->GetURL("/title1.html")));
  content::RenderFrameHost* main_frame = tab->GetPrimaryMainFrame();
  const std::string context_id = main_frame->GetDevToolsFrameToken().ToString();

  auto* dialog_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(tab);
  ASSERT_TRUE(dialog_manager);

  constexpr char kSubscribePromptEvents[] =
      R"({"events":["browsingContext.userPromptOpened",
                    "browsingContext.userPromptClosed"]})";

  std::map<int, base::DictValue> responses;
  std::deque<base::DictValue> events;
  auto read_next = [&](int port_index) {
    base::DictValue message =
        base::test::ParseJsonDict(TakeNext(*extension, port_index));
    if (std::optional<int> id = message.FindInt("id")) {
      responses[*id] = std::move(message);
    } else {
      events.push_back(std::move(message));
    }
  };
  auto wait_for_response = [&](int port_index, int id) -> base::DictValue {
    while (!responses.contains(id) && !HasFailure()) {
      read_next(port_index);
    }
    if (!responses.contains(id)) {
      return base::DictValue();
    }
    base::DictValue response = std::move(responses[id]);
    responses.erase(id);
    return response;
  };
  auto wait_for_event = [&](int port_index) -> base::DictValue {
    while (events.empty() && !HasFailure()) {
      read_next(port_index);
    }
    if (events.empty()) {
      return base::DictValue();
    }
    base::DictValue event = std::move(events.front());
    events.pop_front();
    return event;
  };

  auto expect_opened = [&](int port_index, std::string_view type,
                           std::string_view handler, std::string_view message,
                           std::optional<std::string_view> default_value =
                               std::nullopt) {
    base::DictValue opened = wait_for_event(port_index);
    ASSERT_EQ(opened.FindStr("method"), "browsingContext.userPromptOpened")
        << opened;
    ASSERT_EQ(opened.FindStrByDottedPath("params.context"), context_id)
        << opened;
    ASSERT_EQ(opened.FindStrByDottedPath("params.type"), type) << opened;
    ASSERT_EQ(opened.FindStrByDottedPath("params.handler"), handler) << opened;
    ASSERT_EQ(opened.FindStrByDottedPath("params.message"), message) << opened;
    if (default_value.has_value()) {
      ASSERT_EQ(opened.FindStrByDottedPath("params.defaultValue"),
                *default_value)
          << opened;
    }
  };
  auto expect_closed = [&](int port_index, std::string_view type, bool accepted,
                           std::optional<std::string_view> user_text =
                               std::nullopt) {
    base::DictValue closed = wait_for_event(port_index);
    ASSERT_EQ(closed.FindStr("method"), "browsingContext.userPromptClosed")
        << closed;
    ASSERT_EQ(closed.FindStrByDottedPath("params.context"), context_id)
        << closed;
    ASSERT_EQ(closed.FindStrByDottedPath("params.type"), type) << closed;
    ASSERT_EQ(closed.FindBoolByDottedPath("params.accepted"), accepted)
        << closed;
    if (user_text.has_value()) {
      ASSERT_EQ(closed.FindStrByDottedPath("params.userText"), *user_text)
          << closed;
    }
  };

  // Phase 1: Default `session.new({capabilities: {}})` auto-dismisses prompts.
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(
      Succeeded(SendCommand(*extension, 0, "session.new", kNoCapabilities)));
  ASSERT_TRUE(Succeeded(
      SendCommand(*extension, 0, "session.subscribe", kSubscribePromptEvents)));

  ASSERT_EQ(content::EvalJs(main_frame, "alert('auto alert'); 'done'"), "done");
  ASSERT_NO_FATAL_FAILURE(expect_opened(0, "alert", "dismiss", "auto alert"));
  ASSERT_NO_FATAL_FAILURE(expect_closed(0, "alert", /*accepted=*/false));

  ASSERT_EQ(content::EvalJs(main_frame, "confirm('auto confirm')"), false);
  ASSERT_NO_FATAL_FAILURE(
      expect_opened(0, "confirm", "dismiss", "auto confirm"));
  ASSERT_NO_FATAL_FAILURE(expect_closed(0, "confirm", /*accepted=*/false));

  ASSERT_EQ(
      content::EvalJs(main_frame, "prompt('auto prompt', 'default') === null"),
      true);
  ASSERT_NO_FATAL_FAILURE(
      expect_opened(0, "prompt", "dismiss", "auto prompt", "default"));
  ASSERT_NO_FATAL_FAILURE(expect_closed(0, "prompt", /*accepted=*/false));

  ASSERT_TRUE(responses.empty());
  ASSERT_TRUE(events.empty());
  ASSERT_TRUE(Succeeded(SendCommand(*extension, 0, "session.end")));
  ASSERT_EQ(TakeNext(*extension, 0), "disconnected");
  ASSERT_TRUE(WaitForConnectionCount(0));

  // Phase 2: Requesting `unhandledPromptBehavior` `'ignore'` for `alert`,
  // `confirm`, and `prompt` gives the extension full control.
  constexpr char kIgnorePromptsCapabilities[] =
      R"({"capabilities":{"alwaysMatch":{"unhandledPromptBehavior":{
            "alert":"ignore",
            "confirm":"ignore",
            "prompt":"ignore"
          }}}})";
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(Succeeded(
      SendCommand(*extension, 1, "session.new", kIgnorePromptsCapabilities)));
  ASSERT_TRUE(Succeeded(
      SendCommand(*extension, 1, "session.subscribe", kSubscribePromptEvents)));

  auto send_handle_prompt = [&](bool accept,
                                std::optional<std::string_view> user_text =
                                    std::nullopt) -> std::optional<int> {
    base::DictValue params;
    params.Set("context", context_id);
    params.Set("accept", accept);
    if (user_text.has_value()) {
      params.Set("userText", *user_text);
    }
    const int id = ++last_command_id_;
    const std::string result =
        Send(*extension, 1,
             Command(id, "browsingContext.handleUserPrompt",
                     *base::WriteJson(params)));
    EXPECT_EQ(result, "sent");
    return result == "sent" ? std::optional<int>(id) : std::nullopt;
  };

  // `alert()` stays open until the extension handles it.
  content::ExecuteScriptAsync(main_frame,
                              "alert('ext alert'); window.alertDone = true;");
  ASSERT_NO_FATAL_FAILURE(expect_opened(1, "alert", "ignore", "ext alert"));
  ASSERT_TRUE(dialog_manager->IsShowingDialogForTesting());
  {
    const std::optional<int> handle_id = send_handle_prompt(/*accept=*/true);
    ASSERT_TRUE(handle_id);
    base::DictValue handle_response = wait_for_response(1, *handle_id);
    ASSERT_TRUE(Succeeded(handle_response)) << handle_response;
    ASSERT_NO_FATAL_FAILURE(expect_closed(1, "alert", /*accepted=*/true));
  }
  ASSERT_EQ(content::EvalJs(main_frame, "window.alertDone"), true);

  // `confirm()` stays open and returns `true` when accepted by the extension.
  content::ExecuteScriptAsync(main_frame,
                              "window.confirmResult = confirm('ext confirm');");
  ASSERT_NO_FATAL_FAILURE(expect_opened(1, "confirm", "ignore", "ext confirm"));
  ASSERT_TRUE(dialog_manager->IsShowingDialogForTesting());
  {
    const std::optional<int> handle_id = send_handle_prompt(/*accept=*/true);
    ASSERT_TRUE(handle_id);
    base::DictValue handle_response = wait_for_response(1, *handle_id);
    ASSERT_TRUE(Succeeded(handle_response)) << handle_response;
    ASSERT_NO_FATAL_FAILURE(expect_closed(1, "confirm", /*accepted=*/true));
  }
  ASSERT_EQ(content::EvalJs(main_frame, "window.confirmResult"), true);

  // `prompt()` stays open and receives `userText` provided by the extension.
  content::ExecuteScriptAsync(
      main_frame, "window.promptResult = prompt('ext prompt', 'default');");
  ASSERT_NO_FATAL_FAILURE(
      expect_opened(1, "prompt", "ignore", "ext prompt", "default"));
  ASSERT_TRUE(dialog_manager->IsShowingDialogForTesting());
  {
    const std::optional<int> handle_id =
        send_handle_prompt(/*accept=*/true, "from extension");
    ASSERT_TRUE(handle_id);
    base::DictValue handle_response = wait_for_response(1, *handle_id);
    ASSERT_TRUE(Succeeded(handle_response)) << handle_response;
    ASSERT_NO_FATAL_FAILURE(
        expect_closed(1, "prompt", /*accepted=*/true, "from extension"));
  }
  ASSERT_EQ(content::EvalJs(main_frame, "window.promptResult"),
            "from extension");

  EXPECT_TRUE(responses.empty());
  EXPECT_TRUE(events.empty());
  ASSERT_TRUE(Succeeded(SendCommand(*extension, 1, "session.end")));
  ASSERT_EQ(TakeNext(*extension, 1), "disconnected");
  EXPECT_TRUE(WaitForConnectionCount(0));
  EXPECT_EQ(CountReceived(*extension, 1), "0");
}

class DriverApiAgentTest : public DriverApiTest {
 public:
  DriverApiAgentTest() {
    feature_list_.InitWithFeatures(
        {features::kAgents, features::kAgentsOriginGating,
         extensions_features::kApiAgent},
        {});
  }

 protected:
  static constexpr char kAgentDriverManifest[] =
      R"({
           "name": "chrome.driver agent test",
           "version": "0.1",
           "manifest_version": 3,
           "background": {"service_worker": "script.js"},
           "permissions": ["driver"],
           "agent": {}
         })";

  // Opens a connection and creates a session on it. `index` is the index of the
  // port of the new connection. Returns the session ID from the `session.new`
  // response, or `std::nullopt` on failure.
  std::optional<std::string> StartSession(const Extension& extension,
                                          int index) {
    const std::string connected = Evaluate(extension, "openAndListen()");
    if (connected != "connected") {
      ADD_FAILURE() << connected;
      return std::nullopt;
    }
    base::DictValue session =
        SendCommand(extension, index, "session.new", kNoCapabilities);
    const std::optional<std::string_view> session_id =
        session.FindStrByDottedPath("result.sessionId");
    if (!Succeeded(session) || !session_id) {
      ADD_FAILURE() << session;
      return std::nullopt;
    }
    return std::string(*session_id);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// An agent extension's `chrome.driver` session is registered with its
// `AgentPermissionsManager` under the session ID returned by `session.new`,
// resolves only top-level navigables of non-privileged, non-DevTools tabs in
// the regular profile, and is unregistered when the port disconnects.
IN_PROC_BROWSER_TEST_F(DriverApiAgentTest,
                       RegistersSessionAndResolvesTopLevelNavigables) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  // Allow incognito to verify the resolver still rejects incognito tabs.
  const Extension* extension =
      LoadTestExtension(kAgentDriverManifest, {.allow_in_incognito = true});
  ASSERT_TRUE(extension);

  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(
      tab, embedded_test_server()->GetURL("a.com", "/title1.html")));
  content::RenderFrameHost* subframe =
      AddFrame(tab, embedded_test_server()->GetURL("b.com", "/title2.html"));
  ASSERT_TRUE(subframe);
  content::WebContents* otr_tab = PlatformOpenURLOffTheRecord(
      profile(), embedded_test_server()->GetURL("a.com", "/title3.html"));
  ASSERT_TRUE(otr_tab);
  // An undocked DevTools window has a tab of its own in the regular profile.
  DevToolsWindow* devtools_window =
      DevToolsWindowTesting::OpenDevToolsWindowSync(tab, /*is_docked=*/false);
  content::WebContents* devtools =
      DevToolsWindowTesting::Get(devtools_window)->main_web_contents();
  tabs::TabInterface* devtools_tab =
      tabs::TabInterface::MaybeGetFromContents(devtools);
  ASSERT_TRUE(devtools_tab);

  const std::optional<std::string> session_id = StartSession(*extension, 0);
  ASSERT_TRUE(session_id);

  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);
  agents::AgentPermissionsManager* permissions =
      service->GetPermissionsManager(extension->id());
  ASSERT_TRUE(permissions);

  agents::Agent::Conversation conversation;
  conversation.id = "conv-1";
  ASSERT_TRUE(service->SetConversations(extension->id(), {conversation}));
  ASSERT_TRUE(permissions->AttachSession(*session_id, "conv-1"));

  // Include the incognito and DevTools tab handles in the task so a denial for
  // their navigables proves the resolver rejected them.
  agents::Agent::Conversation::Task task;
  task.permissions.allowed_read_tabs = {
      tabs::TabInterface::GetFromContents(tab)->GetHandle(),
      tabs::TabInterface::GetFromContents(otr_tab)->GetHandle(),
      devtools_tab->GetHandle(),
  };
  ASSERT_TRUE(service->StartTask(extension->id(), "conv-1", task));

  const std::string top_id =
      tab->GetPrimaryMainFrame()->GetDevToolsFrameToken().ToString();
  const std::string subframe_id = subframe->GetDevToolsFrameToken().ToString();
  const std::string otr_id =
      otr_tab->GetPrimaryMainFrame()->GetDevToolsFrameToken().ToString();
  const std::string devtools_id =
      devtools->GetPrimaryMainFrame()->GetDevToolsFrameToken().ToString();
  const std::string unknown_id = base::UnguessableToken::Create().ToString();
  const std::vector<content::WebContents*> mappers = GetPages(GURL(kMapperUrl));
  ASSERT_EQ(mappers.size(), 1u);
  const std::string mapper_id =
      mappers[0]->GetPrimaryMainFrame()->GetDevToolsFrameToken().ToString();

  // A request is approved or refused as a whole, so request each navigable
  // on its own.
  std::vector<std::string> refused_ids = {subframe_id, otr_id,
                                          devtools_id, unknown_id,
                                          mapper_id,   "not-a-navigable"};
  const std::string lower_top_id = base::ToLowerASCII(top_id);
  if (lower_top_id != top_id) {
    refused_ids.push_back(lower_top_id);
  }
  for (const std::string& navigable_id : refused_ids) {
    base::test::TestFuture<agents::RequestAccessResult> future;
    permissions->RequestAccess(*session_id,
                               {{navigable_id, agents::TabAccessLevel::kRead}},
                               future.GetCallback());
    EXPECT_FALSE(future.Take().approved) << navigable_id;
  }

  base::test::TestFuture<agents::RequestAccessResult> future;
  permissions->RequestAccess(*session_id,
                             {{top_id, agents::TabAccessLevel::kRead}},
                             future.GetCallback());
  EXPECT_TRUE(future.Take().approved);
  EXPECT_EQ(
      permissions->GetGrantedAccessForTesting(*session_id),
      agents::NavigableAccessLevels({{top_id, agents::TabAccessLevel::kRead}}));

  ASSERT_EQ(Evaluate(*extension, "closeConnection(0)"), "closed");
  ASSERT_TRUE(WaitForConnectionCount(0));
  EXPECT_FALSE(
      permissions->GetGrantedAccessForTesting(*session_id).has_value());

  DevToolsWindowTesting::CloseDevToolsWindowSync(devtools_window);
}

// Sessions are unregistered on `session.end` and cleaned up safely when the
// agent extension is unloaded while a connection is open.
IN_PROC_BROWSER_TEST_F(DriverApiAgentTest,
                       UnregistersOnSessionEndAndExtensionUnload) {
  const Extension* extension = LoadTestExtension(kAgentDriverManifest);
  ASSERT_TRUE(extension);
  const ExtensionId extension_id = extension->id();

  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);
  agents::AgentPermissionsManager* permissions =
      service->GetPermissionsManager(extension_id);
  ASSERT_TRUE(permissions);

  const std::optional<std::string> first_id = StartSession(*extension, 0);
  ASSERT_TRUE(first_id);
  EXPECT_TRUE(permissions->GetGrantedAccessForTesting(*first_id).has_value());

  ASSERT_TRUE(Succeeded(SendCommand(*extension, 0, "session.end")));
  EXPECT_EQ(TakeNext(*extension, 0), "disconnected");
  ASSERT_TRUE(WaitForConnectionCount(0));
  EXPECT_FALSE(permissions->GetGrantedAccessForTesting(*first_id).has_value());

  const std::optional<std::string> second_id = StartSession(*extension, 1);
  ASSERT_TRUE(second_id);
  EXPECT_TRUE(permissions->GetGrantedAccessForTesting(*second_id).has_value());

  UnloadExtension(extension_id);
  ASSERT_TRUE(WaitForConnectionCount(0));
  EXPECT_EQ(service->GetPermissionsManager(extension_id), nullptr);
}

// A non-agent extension using `chrome.driver` still works and does not register
// anything with `AgentService`.
IN_PROC_BROWSER_TEST_F(DriverApiAgentTest, NonAgentExtensionIsNotRegistered) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);

  ASSERT_TRUE(StartSession(*extension, 0));

  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);
  EXPECT_EQ(service->GetPermissionsManager(extension->id()), nullptr);
  EXPECT_TRUE(service->agents().empty());

  ASSERT_EQ(Evaluate(*extension, "closeConnection(0)"), "closed");
  ASSERT_TRUE(WaitForConnectionCount(0));
}

// An open registered agent session is cleaned up cleanly on profile shutdown.
IN_PROC_BROWSER_TEST_F(DriverApiAgentTest, OpenAtShutdown) {
  const Extension* extension = LoadTestExtension(kAgentDriverManifest);
  ASSERT_TRUE(extension);

  const std::optional<std::string> session_id = StartSession(*extension, 0);
  ASSERT_TRUE(session_id);

  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);
  agents::AgentPermissionsManager* permissions =
      service->GetPermissionsManager(extension->id());
  ASSERT_TRUE(permissions);
  EXPECT_TRUE(permissions->GetGrantedAccessForTesting(*session_id).has_value());
}

// `goog:session.requestAccess` in a restricted agent session routes through
// `DriverConnectionManager::Connection::OnAccessRequested()` to
// `AgentPermissionsManager::RequestAccess()`.
IN_PROC_BROWSER_TEST_F(DriverApiAgentTest,
                       RestrictedSessionAccessRequestsRouteToManager) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  const Extension* extension = LoadTestExtension(kAgentDriverManifest);
  ASSERT_TRUE(extension);

  ASSERT_TRUE(
      NavigateToURL(GetActiveWebContents(),
                    embedded_test_server()->GetURL("a.com", "/title1.html")));
  content::WebContents* tab = GetActiveWebContents();
  const std::string top_id =
      tab->GetPrimaryMainFrame()->GetDevToolsFrameToken().ToString();

  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  base::DictValue session = SendCommand(
      *extension, 0, "session.new",
      R"({"capabilities":{"alwaysMatch":{"goog:sessionType":"restricted"}}})");
  ASSERT_TRUE(Succeeded(session)) << session;
  const std::optional<std::string_view> session_id_view =
      session.FindStrByDottedPath("result.sessionId");
  ASSERT_TRUE(session_id_view) << session;
  const std::string session_id(*session_id_view);

  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);
  agents::AgentPermissionsManager* permissions =
      service->GetPermissionsManager(extension->id());
  ASSERT_TRUE(permissions);

  agents::Agent::Conversation conversation;
  conversation.id = "conv-1";
  ASSERT_TRUE(service->SetConversations(extension->id(), {conversation}));
  ASSERT_TRUE(permissions->AttachSession(session_id, "conv-1"));

  agents::Agent::Conversation::Task task;
  task.permissions.allowed_read_tabs = {
      tabs::TabInterface::GetFromContents(tab)->GetHandle(),
  };
  ASSERT_TRUE(service->StartTask(extension->id(), "conv-1", task));

  // Requesting `write` on a read-only tab is refused by the manager.
  base::DictValue write_grant;
  write_grant.Set("context", top_id);
  write_grant.Set("commands",
                  base::ListValue().Append("browsingContext.navigate"));
  write_grant.Set("events", base::ListValue());
  base::DictValue write_request;
  write_request.Set("grants", base::ListValue().Append(std::move(write_grant)));
  base::DictValue write_response =
      SendCommand(*extension, 0, "goog:session.requestAccess",
                  *base::WriteJson(write_request));
  EXPECT_EQ(write_response.FindStr("error"), "unsupported operation");
  EXPECT_THAT(std::string(write_response.FindStr("message").value_or("")),
              testing::HasSubstr(
                  "The active task does not allow the requested access."));

  // Requesting `read` on the same tab is approved by the manager and allows
  // read commands.
  base::DictValue read_grant;
  read_grant.Set("context", top_id);
  read_grant.Set("commands",
                 base::ListValue().Append("browsingContext.locateNodes"));
  read_grant.Set("events", base::ListValue());
  base::DictValue read_request;
  read_request.Set("grants", base::ListValue().Append(std::move(read_grant)));
  base::DictValue read_response =
      SendCommand(*extension, 0, "goog:session.requestAccess",
                  *base::WriteJson(read_request));
  ASSERT_TRUE(Succeeded(read_response)) << read_response;
  EXPECT_EQ(
      permissions->GetGrantedAccessForTesting(session_id),
      agents::NavigableAccessLevels({{top_id, agents::TabAccessLevel::kRead}}));

  base::DictValue locate_params;
  locate_params.Set("context", top_id);
  locate_params.SetByDottedPath("locator.type", "css");
  locate_params.SetByDottedPath("locator.value", "body");
  base::DictValue locate_response =
      SendCommand(*extension, 0, "browsingContext.locateNodes",
                  *base::WriteJson(locate_params));
  EXPECT_TRUE(Succeeded(locate_response)) << locate_response;

  ASSERT_EQ(Evaluate(*extension, "closeConnection(0)"), "closed");
  ASSERT_TRUE(WaitForConnectionCount(0));
}

// `AgentNavigationThrottle` gates `browsingContext.navigate` calls (including
// redirects) in a tab belonging to an active task's write set, and auto-approve
// allows unlisted HTTP(S) destinations while still blocking non-HTTP(S)
// schemes.
IN_PROC_BROWSER_TEST_F(DriverApiAgentTest, GatesBidiNavigateByTaskOrigins) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  const Extension* extension = LoadTestExtension(kAgentDriverManifest);
  ASSERT_TRUE(extension);

  const GURL start_url =
      embedded_test_server()->GetURL("start.example", "/title1.html");
  const GURL same_origin_url =
      embedded_test_server()->GetURL("start.example", "/title2.html");
  const GURL allowed_url =
      embedded_test_server()->GetURL("allowed.example", "/title1.html");
  const GURL blocked_url =
      embedded_test_server()->GetURL("blocked.example", "/title1.html");
  const GURL redirect_url = embedded_test_server()->GetURL(
      "allowed.example", "/server-redirect?" + blocked_url.spec());

  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(tab, start_url));
  const std::string context_id =
      tab->GetPrimaryMainFrame()->GetDevToolsFrameToken().ToString();

  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);
  agents::Agent::Conversation conversation;
  conversation.id = "conv-1";
  ASSERT_TRUE(service->SetConversations(extension->id(), {conversation}));
  agents::Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {
      tabs::TabInterface::GetFromContents(tab)->GetHandle()};
  task.permissions.allowed_origins = {url::Origin::Create(allowed_url)};
  ASSERT_TRUE(service->StartTask(extension->id(), "conv-1", std::move(task)));

  ASSERT_TRUE(StartSession(*extension, 0));

  auto navigate = [&](const GURL& url) {
    base::DictValue params;
    params.Set("context", context_id);
    params.Set("url", url.spec());
    params.Set("wait", "complete");
    return SendCommand(*extension, 0, "browsingContext.navigate",
                       *base::WriteJson(params));
  };

  // Same-origin and task-allowed cross-origin navigations succeed.
  base::DictValue response = navigate(same_origin_url);
  EXPECT_TRUE(Succeeded(response)) << response;
  EXPECT_EQ(tab->GetLastCommittedURL(), same_origin_url);

  response = navigate(allowed_url);
  ASSERT_TRUE(Succeeded(response)) << response;
  ASSERT_EQ(tab->GetLastCommittedURL(), allowed_url);

  // Disallowed destinations and redirects to disallowed origins reject with
  // ERR_ABORTED and leave the tab on its previous page.
  response = navigate(blocked_url);
  EXPECT_EQ(GetErrorCode(response), "unknown error") << response;
  EXPECT_EQ(response.FindStr("message"), "net::ERR_ABORTED") << response;
  EXPECT_EQ(tab->GetLastCommittedURL(), allowed_url);
  EXPECT_FALSE(tab->GetPrimaryMainFrame()->IsErrorDocument());

  response = navigate(redirect_url);
  EXPECT_EQ(GetErrorCode(response), "unknown error") << response;
  EXPECT_EQ(response.FindStr("message"), "net::ERR_ABORTED") << response;
  EXPECT_EQ(tab->GetLastCommittedURL(), allowed_url);
  EXPECT_FALSE(tab->GetPrimaryMainFrame()->IsErrorDocument());

  // Auto-approve allows unlisted HTTP(S) destinations while still blocking
  // non-HTTP(S) schemes.
  service->SetAutoApprovePermissions(true);
  response = navigate(blocked_url);
  ASSERT_TRUE(Succeeded(response)) << response;
  ASSERT_EQ(tab->GetLastCommittedURL(), blocked_url);

  response = navigate(GURL("chrome://version/"));
  EXPECT_EQ(GetErrorCode(response), "unknown error") << response;
  EXPECT_EQ(response.FindStr("message"), "net::ERR_ABORTED") << response;
  EXPECT_EQ(tab->GetLastCommittedURL(), blocked_url);
  EXPECT_FALSE(tab->GetPrimaryMainFrame()->IsErrorDocument());

  ASSERT_TRUE(Succeeded(SendCommand(*extension, 0, "session.end")));
  EXPECT_EQ(TakeNext(*extension, 0), "disconnected");
  EXPECT_TRUE(WaitForConnectionCount(0));
  EXPECT_EQ(CountReceived(*extension, 0), "0");
}

// Shrinking task permissions or stopping a task notifies the BiDi mapper via
// `NotifyAccessChanged()`, emits `goog:session.changed`, and blocks subsequent
// commands that exceed the remaining level.
IN_PROC_BROWSER_TEST_F(DriverApiAgentTest,
                       RestrictedSessionRevokesAccessOnShrinkAndStop) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  const Extension* extension = LoadTestExtension(kAgentDriverManifest);
  ASSERT_TRUE(extension);

  const GURL url = embedded_test_server()->GetURL("a.com", "/title1.html");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), url));
  content::WebContents* tab = GetActiveWebContents();
  const std::string top_id =
      tab->GetPrimaryMainFrame()->GetDevToolsFrameToken().ToString();

  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  base::DictValue session = SendCommand(
      *extension, 0, "session.new",
      R"({"capabilities":{"alwaysMatch":{"goog:sessionType":"restricted"}}})");
  ASSERT_TRUE(Succeeded(session)) << session;
  const std::optional<std::string_view> session_id_view =
      session.FindStrByDottedPath("result.sessionId");
  ASSERT_TRUE(session_id_view) << session;
  const std::string session_id(*session_id_view);

  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);
  agents::AgentPermissionsManager* permissions =
      service->GetPermissionsManager(extension->id());
  ASSERT_TRUE(permissions);

  agents::Agent::Conversation conversation;
  conversation.id = "conv-1";
  ASSERT_TRUE(service->SetConversations(extension->id(), {conversation}));
  ASSERT_TRUE(permissions->AttachSession(session_id, "conv-1"));

  const tabs::TabHandle tab_handle =
      tabs::TabInterface::GetFromContents(tab)->GetHandle();
  agents::Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {tab_handle};
  ASSERT_TRUE(service->StartTask(extension->id(), "conv-1", task));

  // Request separate read and write grants on the tab so downgrading write to
  // read removes only the write grant.
  base::DictValue read_grant;
  read_grant.Set("context", top_id);
  read_grant.Set("commands",
                 base::ListValue().Append("browsingContext.locateNodes"));
  read_grant.Set("events", base::ListValue());
  base::DictValue write_grant;
  write_grant.Set("context", top_id);
  write_grant.Set("commands",
                  base::ListValue().Append("browsingContext.reload"));
  write_grant.Set("events", base::ListValue());
  base::DictValue access_request;
  access_request.Set("grants", base::ListValue()
                                   .Append(std::move(read_grant))
                                   .Append(std::move(write_grant)));
  base::DictValue access_response =
      SendCommand(*extension, 0, "goog:session.requestAccess",
                  *base::WriteJson(access_request));
  ASSERT_TRUE(Succeeded(access_response)) << access_response;

  // Downgrade the task to read-only: the write grant is revoked and the
  // extension receives `goog:session.changed` with only the read grant left.
  agents::Agent::Conversation::Permissions read_only;
  read_only.allowed_read_tabs = {tab_handle};
  ASSERT_TRUE(
      service->UpdateTaskPermissions(extension->id(), "conv-1", read_only));

  base::DictValue shrink_event =
      base::test::ParseJsonDict(TakeNext(*extension, 0));
  EXPECT_EQ(shrink_event.FindStr("method"), "goog:session.changed");
  EXPECT_EQ(shrink_event.FindStrByDottedPath("params.reason"),
            "Task permissions changed.");
  const base::ListValue* shrink_grants =
      shrink_event.FindListByDottedPath("params.grants");
  ASSERT_TRUE(shrink_grants) << shrink_event;
  EXPECT_EQ(shrink_grants->size(), 1u);

  base::DictValue reload_params;
  reload_params.Set("context", top_id);
  base::DictValue reload_response = SendCommand(
      *extension, 0, "browsingContext.reload", *base::WriteJson(reload_params));
  EXPECT_EQ(reload_response.FindStr("error"), "unsupported operation");

  base::DictValue locate_params;
  locate_params.Set("context", top_id);
  locate_params.SetByDottedPath("locator.type", "css");
  locate_params.SetByDottedPath("locator.value", "body");
  base::DictValue locate_response =
      SendCommand(*extension, 0, "browsingContext.locateNodes",
                  *base::WriteJson(locate_params));
  EXPECT_TRUE(Succeeded(locate_response)) << locate_response;

  // Stopping the task revokes the remaining read grant too.
  ASSERT_TRUE(service->StopTask(extension->id(), "conv-1"));

  base::DictValue stop_event =
      base::test::ParseJsonDict(TakeNext(*extension, 0));
  EXPECT_EQ(stop_event.FindStr("method"), "goog:session.changed");
  EXPECT_EQ(stop_event.FindStrByDottedPath("params.reason"),
            "The task stopped.");
  const base::ListValue* stop_grants =
      stop_event.FindListByDottedPath("params.grants");
  ASSERT_TRUE(stop_grants) << stop_event;
  EXPECT_TRUE(stop_grants->empty());

  base::DictValue locate_after_stop =
      SendCommand(*extension, 0, "browsingContext.locateNodes",
                  *base::WriteJson(locate_params));
  EXPECT_EQ(locate_after_stop.FindStr("error"), "unsupported operation");

  ASSERT_EQ(Evaluate(*extension, "closeConnection(0)"), "closed");
  ASSERT_TRUE(WaitForConnectionCount(0));
}

}  // namespace

}  // namespace extensions
