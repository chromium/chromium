// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "base/json/json_writer.h"
#include "base/strings/strcat.h"
#include "base/test/values_test_util.h"
#include "base/values.h"
#include "chrome/browser/extensions/api/driver/driver_api_test_base.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/common/extension.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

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

}  // namespace

}  // namespace extensions
