// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/local_cdp_client.h"

#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/strings/stringprintf.h"
#include "base/test/values_test_util.h"
#include "base/time/time.h"
#include "base/values.h"
#include "remoting/test/local_cdp_websocket.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting::test {

namespace {

using ::testing::Optional;

class FakeLocalCdpWebSocket : public LocalCdpWebSocket {
 public:
  bool Connect(uint16_t port,
               std::string_view ws_path,
               base::TimeDelta /*timeout*/) override {
    connected_ = connect_result;
    last_port = port;
    last_ws_path = std::string(ws_path);
    return connected_;
  }

  void Close() override {
    connected_ = false;
    close_calls++;
  }

  bool SendText(std::string_view message, base::TimeTicks deadline) override {
    if (!connected_ || fail_send) {
      return false;
    }
    last_send_deadline = deadline;
    sent_messages.emplace_back(message);
    return true;
  }

  bool RecvText(base::TimeTicks deadline, std::string& out_message) override {
    last_recv_deadline = deadline;
    if (on_recv) {
      on_recv.Run();
    }
    if (!connected_ || incoming.empty()) {
      return false;
    }
    out_message = std::move(incoming.front());
    incoming.pop_front();
    return true;
  }

  bool IsConnected() const override { return connected_; }

  bool connect_result = true;
  bool fail_send = false;
  uint16_t last_port = 0;
  std::string last_ws_path;
  int close_calls = 0;
  base::TimeTicks last_send_deadline;
  base::TimeTicks last_recv_deadline;
  std::vector<std::string> sent_messages;
  std::deque<std::string> incoming;
  base::RepeatingClosure on_recv;

 private:
  bool connected_ = false;
};

TEST(LocalCdpClientTest, CallFormatsBrowserAndSessionRequests) {
  auto fake_ws = std::make_unique<FakeLocalCdpWebSocket>();
  FakeLocalCdpWebSocket* ws = fake_ws.get();
  LocalCdpClient client(std::move(fake_ws));
  ASSERT_TRUE(client.Connect(9222, "/devtools/browser/1"));
  EXPECT_EQ(ws->last_port, 9222u);
  EXPECT_EQ(ws->last_ws_path, "/devtools/browser/1");

  // Browser-level call omits sessionId and skips malformed/non-dict frames.
  ws->incoming.push_back("not-json");
  ws->incoming.push_back("[1,2,3]");
  ws->incoming.push_back(R"({"id": 1, "result": {"windowId": 7}})");
  std::optional<base::DictValue> res =
      client.Call("Browser.getWindowForTarget");
  ASSERT_TRUE(res.has_value());
  EXPECT_THAT(res->FindInt("windowId"), Optional(7));
  EXPECT_EQ(ws->last_send_deadline, ws->last_recv_deadline);
  ASSERT_EQ(ws->sent_messages.size(), 1u);
  base::DictValue req1 = base::test::ParseJsonDict(ws->sent_messages[0]);
  EXPECT_THAT(req1.FindInt("id"), Optional(1));
  EXPECT_THAT(req1.FindStr("method"),
              Optional(std::string_view("Browser.getWindowForTarget")));
  EXPECT_FALSE(req1.contains("sessionId"));

  // Session-level call includes sessionId; omitted result yields empty dict.
  ws->incoming.push_back(R"({"id": 2})");
  base::DictValue params;
  params.Set("url", "file:///a.html");
  std::optional<base::DictValue> res2 =
      client.Call("Page.navigate", std::move(params), "session-1");
  ASSERT_TRUE(res2.has_value());
  EXPECT_TRUE(res2->empty());
  base::DictValue req2 = base::test::ParseJsonDict(ws->sent_messages[1]);
  EXPECT_THAT(req2.FindStr("sessionId"),
              Optional(std::string_view("session-1")));
}

TEST(LocalCdpClientTest, CallRejectsCdpErrorsAndTransportFailures) {
  auto fake_ws = std::make_unique<FakeLocalCdpWebSocket>();
  FakeLocalCdpWebSocket* ws = fake_ws.get();
  LocalCdpClient client(std::move(fake_ws));
  ASSERT_TRUE(client.Connect(9222, "/devtools/browser/1"));

  // Dict CDP error returns std::nullopt.
  ws->incoming.push_back(
      R"({"id": 1, "error": {"code": -32000, "message": "Target closed"}})");
  EXPECT_FALSE(client.Call("Page.enable", {}, "session-1").has_value());

  // Non-dict CDP error payload also returns std::nullopt.
  ws->incoming.push_back(R"({"id": 2, "error": "unexpected"})");
  EXPECT_FALSE(client.Call("Page.enable", {}, "session-1").has_value());

  // RecvText failure (empty queue) returns std::nullopt.
  EXPECT_FALSE(client.Call("Page.enable", {}, "session-1").has_value());

  // Zero timeout exits before calling RecvText after sending the request.
  const size_t sent_before = ws->sent_messages.size();
  EXPECT_FALSE(client.Call("Page.enable", {}, "session-1", base::TimeDelta())
                   .has_value());
  EXPECT_EQ(ws->sent_messages.size(), sent_before + 1);

  // Transport send failure returns std::nullopt.
  ws->fail_send = true;
  EXPECT_FALSE(client.Call("Page.enable", {}, "session-1").has_value());
}

TEST(LocalCdpClientTest, DropsStaleMismatchedResponsesAndResetsOnReconnect) {
  auto fake_ws = std::make_unique<FakeLocalCdpWebSocket>();
  FakeLocalCdpWebSocket* ws = fake_ws.get();
  LocalCdpClient client(std::move(fake_ws));
  ASSERT_TRUE(client.Connect(9222, "/devtools/browser/1"));

  // Stale response for an unrelated id is dropped while awaiting id=1.
  ws->incoming.push_back(R"({"id": 99, "result": {"stale": true}})");
  ws->incoming.push_back(R"({"id": 1, "result": {"seq": "first"}})");
  std::optional<base::DictValue> r1 = client.Call("Test.first");
  ASSERT_TRUE(r1.has_value());
  EXPECT_THAT(r1->FindStr("seq"), Optional(std::string_view("first")));

  // Buffer an event, then Close + Connect resets next_id_ to 1 and drops
  // buffered events.
  ws->incoming.push_back(
      R"({"method": "Page.loadEventFired", "sessionId": "session-1"})");
  ws->incoming.push_back(R"({"id": 2, "result": {}})");
  ASSERT_TRUE(client.Call("Test.second").has_value());

  client.Close();
  EXPECT_EQ(ws->close_calls, 1);
  ASSERT_TRUE(client.Connect(9223, "/devtools/browser/2"));
  EXPECT_FALSE(client.WaitForEvent("Page.loadEventFired", "session-1",
                                   base::TimeDelta()));

  ws->incoming.push_back(R"({"id": 1, "result": {"reconnected": true}})");
  std::optional<base::DictValue> r3 = client.Call("Test.afterReconnect");
  ASSERT_TRUE(r3.has_value());
  EXPECT_THAT(r3->FindBool("reconnected"), Optional(true));
  base::DictValue req3 = base::test::ParseJsonDict(ws->sent_messages.back());
  EXPECT_THAT(req3.FindInt("id"), Optional(1));

  // Calling Connect() on an already-connected client closes the existing
  // transport even when the new Connect() attempt fails.
  ws->connect_result = false;
  EXPECT_FALSE(client.Connect(9224, "invalid-path"));
  EXPECT_FALSE(ws->IsConnected());
  EXPECT_EQ(ws->close_calls, 2);
}

TEST(LocalCdpClientTest, CapsBufferedEventsToMaxBufferedEvents) {
  auto fake_ws = std::make_unique<FakeLocalCdpWebSocket>();
  FakeLocalCdpWebSocket* ws = fake_ws.get();
  LocalCdpClient client(std::move(fake_ws));
  ASSERT_TRUE(client.Connect(9222, "/devtools/browser/1"));

  for (size_t i = 0; i < LocalCdpClient::kMaxBufferedEvents + 5; ++i) {
    ws->incoming.push_back(
        base::StringPrintf(R"({"method":"Evt.%zu","sessionId":"s1"})", i));
  }
  // Non-event dicts (missing string "method") must be dropped without evicting
  // buffered events.
  ws->incoming.push_back(R"({"id": null, "error": "parse"})");
  ws->incoming.push_back(R"({"foo": "bar"})");
  ws->incoming.push_back(R"({"method": 123})");
  ws->incoming.push_back(R"({"id": 1, "result": {}})");
  ASSERT_TRUE(client.Call("Test.flood").has_value());

  // Oldest 5 events were evicted; the 6th and newest remain buffered even with
  // a zero timeout.
  EXPECT_FALSE(client.WaitForEvent("Evt.0", "s1", base::TimeDelta()));
  EXPECT_FALSE(client.WaitForEvent("Evt.4", "s1", base::TimeDelta()));
  EXPECT_TRUE(client.WaitForEvent("Evt.5", "s1", base::TimeDelta()));
  const std::string newest =
      base::StringPrintf("Evt.%zu", LocalCdpClient::kMaxBufferedEvents + 4);
  EXPECT_TRUE(client.WaitForEvent(newest, "s1", base::TimeDelta()));
}

enum class EventDeliveryOrder {
  kBeforeResponse,
  kAfterResponse,
};

class LocalCdpClientWaitForEventTest
    : public ::testing::TestWithParam<EventDeliveryOrder> {};

TEST_P(LocalCdpClientWaitForEventTest,
       FiltersEventsAndReadsFromSocketWhenNeeded) {
  auto fake_ws = std::make_unique<FakeLocalCdpWebSocket>();
  FakeLocalCdpWebSocket* ws = fake_ws.get();
  LocalCdpClient client(std::move(fake_ws));
  ASSERT_TRUE(client.Connect(9222, "/devtools/browser/1"));

  constexpr std::string_view kWrongSessionEvent =
      R"({"method":"Page.loadEventFired","sessionId":"wrong-session"})";
  constexpr std::string_view kNoSessionEvent =
      R"({"method":"Page.loadEventFired"})";
  constexpr std::string_view kWrongMethodEvent =
      R"({"method":"Page.frameNavigated","sessionId":"session-1"})";
  constexpr std::string_view kMatchEvent =
      R"({"method":"Page.loadEventFired","sessionId":"session-1"})";

  if (GetParam() == EventDeliveryOrder::kBeforeResponse) {
    ws->incoming.emplace_back(kWrongSessionEvent);
    ws->incoming.emplace_back(kNoSessionEvent);
    ws->incoming.emplace_back(kWrongMethodEvent);
    ws->incoming.emplace_back(kMatchEvent);
    ws->incoming.push_back(R"({"id": 1, "result": {"frameId": "f1"}})");
  } else {
    ws->incoming.push_back(R"({"id": 1, "result": {"frameId": "f1"}})");
    ws->incoming.push_back("not-json");
    ws->incoming.push_back("[1]");
    ws->incoming.emplace_back(kWrongSessionEvent);
    ws->incoming.emplace_back(kNoSessionEvent);
    ws->incoming.emplace_back(kWrongMethodEvent);
    ws->incoming.push_back(R"({"id": 99, "result": {"stale": true}})");
    ws->incoming.emplace_back(kMatchEvent);
  }

  ASSERT_TRUE(client.Call("Page.navigate", {}, "session-1").has_value());

  // Already-buffered event must match even with a zero timeout; unbuffered
  // event requires a non-zero timeout to pump RecvText().
  if (GetParam() == EventDeliveryOrder::kBeforeResponse) {
    EXPECT_TRUE(client.WaitForEvent("Page.loadEventFired", "session-1",
                                    base::TimeDelta()));
  } else {
    EXPECT_FALSE(client.WaitForEvent("Page.loadEventFired", "session-1",
                                     base::TimeDelta()));
    EXPECT_TRUE(client.WaitForEvent("Page.loadEventFired", "session-1"));
  }

  // A second wait for the same event must fail now that the matching event was
  // consumed (only wrong-session / missing-session / wrong-method decoys
  // remain).
  EXPECT_FALSE(client.WaitForEvent("Page.loadEventFired", "session-1"));

  // Empty session_id acts as a wildcard matching buffered events regardless of
  // sessionId.
  EXPECT_TRUE(
      client.WaitForEvent("Page.loadEventFired", "", base::TimeDelta()));
}

INSTANTIATE_TEST_SUITE_P(
    DeliveryOrders,
    LocalCdpClientWaitForEventTest,
    ::testing::Values(EventDeliveryOrder::kBeforeResponse,
                      EventDeliveryOrder::kAfterResponse),
    [](const testing::TestParamInfo<EventDeliveryOrder>& info) {
      return info.param == EventDeliveryOrder::kBeforeResponse
                 ? "BeforeResponse"
                 : "AfterResponse";
    });

TEST(LocalCdpClientTest, RejectsReentrantCallWaitConnectAndClose) {
  auto fake_ws = std::make_unique<FakeLocalCdpWebSocket>();
  FakeLocalCdpWebSocket* ws = fake_ws.get();
  LocalCdpClient client(std::move(fake_ws));
  ASSERT_TRUE(client.Connect(9222, "/devtools/browser/1"));

  int recv_count = 0;
  bool reentrant_call_succeeded = true;
  bool reentrant_wait_succeeded = true;
  bool reentrant_connect_succeeded = true;
  bool reentrant_clear_ran = false;
  ws->on_recv = base::BindRepeating(
      [](LocalCdpClient* c, int* count, bool* call_ok, bool* wait_ok,
         bool* connect_ok, bool* clear_ran) {
        ++(*count);
        if (*count == 1) {
          *call_ok = c->Call("Reentrant.method").has_value();
          *wait_ok = c->WaitForEvent("Page.loadEventFired", "session-1");
          *connect_ok = c->Connect(1234, "/reentrant");
          c->Close();
        } else if (*count == 2) {
          // After the first RecvText() buffered Page.loadEventFired, exercise
          // the documented contract that ClearEvents() is safe re-entrantly
          // while an outer Call() is still in flight.
          c->ClearEvents();
          *clear_ran = true;
        }
      },
      &client, &recv_count, &reentrant_call_succeeded,
      &reentrant_wait_succeeded, &reentrant_connect_succeeded,
      &reentrant_clear_ran);

  ws->incoming.push_back(
      R"({"method": "Page.loadEventFired", "sessionId": "session-1"})");
  ws->incoming.push_back(R"({"id": 1, "result": {"ok": true}})");
  std::optional<base::DictValue> res = client.Call("Outer.method");
  ASSERT_TRUE(res.has_value());
  EXPECT_THAT(res->FindBool("ok"), Optional(true));
  EXPECT_EQ(recv_count, 2);
  EXPECT_FALSE(reentrant_call_succeeded);
  EXPECT_FALSE(reentrant_wait_succeeded);
  EXPECT_FALSE(reentrant_connect_succeeded);
  EXPECT_TRUE(reentrant_clear_ran);
  EXPECT_EQ(ws->sent_messages.size(), 1u);
  EXPECT_EQ(ws->close_calls, 0);
  EXPECT_EQ(ws->last_port, 9222u);

  // Re-entrant ClearEvents() during Call() dropped Page.loadEventFired.
  EXPECT_FALSE(client.WaitForEvent("Page.loadEventFired", "session-1",
                                   base::TimeDelta()));
}

}  // namespace

}  // namespace remoting::test
