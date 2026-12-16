// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/chromedriver/server/bidi_router.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/synchronization/atomic_flag.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/test/chromedriver/chrome/status.h"
#include "chrome/test/chromedriver/net/timeout.h"
#include "chrome/test/chromedriver/server/http_server.h"
#include "net/server/http_server_request_info.h"
#include "net/server/http_server_response_info.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using testing::ElementsAre;
using testing::IsEmpty;

// Records the calls that the router posts to the IO thread.
class FakeHttpServer : public HttpServerInterface {
 public:
  explicit FakeHttpServer(std::string name) : name_(std::move(name)) {}
  ~FakeHttpServer() override = default;

  void Close(int connection_id) override {
    calls_.push_back(name_ + " close " + base::NumberToString(connection_id));
  }

  void AcceptWebSocket(int connection_id,
                       const net::HttpServerRequestInfo& request) override {
    calls_.push_back(name_ + " accept " + base::NumberToString(connection_id));
  }

  void SendOverWebSocket(int connection_id, const std::string& data) override {
    calls_.push_back(name_ + " send " + base::NumberToString(connection_id));
    sent_.push_back(data);
  }

  void SendResponse(
      int connection_id,
      const net::HttpServerResponseInfo& response,
      const net::NetworkTrafficAnnotationTag& traffic_annotation) override {
    calls_.push_back(name_ + " reject " + base::NumberToString(connection_id) +
                     " " + base::NumberToString(response.status_code()));
  }

  const std::vector<std::string>& calls() const { return calls_; }

  // Returns the raw messages sent over the WebSockets.
  const std::vector<std::string>& sent_raw() const { return sent_; }

  // Returns the messages sent over the WebSockets and forgets them.
  std::vector<base::DictValue> TakeSentMessages() {
    std::vector<base::DictValue> result;
    for (const std::string& data : sent_) {
      std::optional<base::Value> value =
          base::JSONReader::Read(data, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
      EXPECT_TRUE(value && value->is_dict()) << data;
      result.push_back(value && value->is_dict() ? std::move(value->GetDict())
                                                 : base::DictValue());
    }
    sent_.clear();
    return result;
  }

 private:
  const std::string name_;
  std::vector<std::string> calls_;
  std::vector<std::string> sent_;
};

struct SessionCommandCall {
  base::DictValue params;
  std::string session_id;
  CommandCallback callback;
};

base::DictValue ParseDict(const std::string& json) {
  std::optional<base::Value> value =
      base::JSONReader::Read(json, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  EXPECT_TRUE(value && value->is_dict()) << json;
  return value && value->is_dict() ? std::move(value->GetDict())
                                   : base::DictValue();
}

// Extracts the BiDi command from Runtime.evaluate("onBidiMessage(...)").
base::DictValue ExtractBidiCommand(const base::DictValue& cdp_command) {
  std::optional<std::string_view> expression =
      cdp_command.FindStrByDottedPath("params.expression");
  EXPECT_TRUE(expression);
  if (!expression) {
    return base::DictValue();
  }
  const std::string_view prefix = "onBidiMessage(";
  EXPECT_TRUE(base::StartsWith(*expression, prefix)) << *expression;
  EXPECT_TRUE(base::EndsWith(*expression, ")")) << *expression;
  std::string_view literal =
      expression->substr(prefix.size(), expression->size() - prefix.size() - 1);
  std::optional<base::Value> json =
      base::JSONReader::Read(literal, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  EXPECT_TRUE(json && json->is_string()) << literal;
  return json && json->is_string() ? ParseDict(json->GetString())
                                   : base::DictValue();
}

std::string CdpResponse(const std::string& cdp_session_id, int id) {
  base::DictValue message;
  message.Set("id", id);
  message.Set("result", base::DictValue());
  message.Set("sessionId", cdp_session_id);
  return base::WriteJson(message).value_or("");
}

std::string BindingCalled(const std::string& cdp_session_id,
                          const std::string& payload_json) {
  base::DictValue params;
  params.Set("name", "sendBidiResponse");
  params.Set("payload", payload_json);
  base::DictValue message;
  message.Set("method", "Runtime.bindingCalled");
  message.Set("params", std::move(params));
  message.Set("sessionId", cdp_session_id);
  return base::WriteJson(message).value_or("");
}

net::HttpServerRequestInfo Request(const std::string& path) {
  net::HttpServerRequestInfo info;
  info.path = path;
  return info;
}

// Returns a BiDi command of ChromeDriver itself.
base::DictValue InternalCommand(int id) {
  base::DictValue command;
  command.Set("id", id);
  command.Set("method", "session.end");
  command.Set("params", base::DictValue());
  command.Set("goog:channel", "/internal");
  return command;
}

class BidiRouterTest : public testing::Test {
 protected:
  BidiRouterTest()
      : router_(base::SingleThreadTaskRunner::GetCurrentDefault()) {
    router_.SetSessionCommands(
        base::BindRepeating(&BidiRouterTest::RecordCall,
                            base::Unretained(&new_session_calls_)),
        base::BindRepeating(&BidiRouterTest::RecordCall,
                            base::Unretained(&end_session_calls_)));
  }

  static void RecordCall(std::vector<SessionCommandCall>* calls,
                         const base::DictValue& params,
                         const std::string& session_id,
                         const CommandCallback& callback) {
    calls->push_back(SessionCommandCall{params.Clone(), session_id, callback});
  }

  void OnCdpCommand(std::string message) {
    cdp_commands_.push_back(ParseDict(message));
  }

  // Returns the fake transport. It records the CDP commands of the router.
  SyncWebSocket::PostMessageCallback PostMessageCallback() {
    return base::BindRepeating(&BidiRouterTest::OnCdpCommand,
                               base::Unretained(this));
  }

  // Registers a session and answers the setup commands of the router.
  void RegisterSession(const std::string& session_id,
                       const std::string& cdp_session_id) {
    BidiSessionRegistration registration;
    registration.session_id = session_id;
    registration.cdp_session_id = cdp_session_id;
    registration.mapper_target_id = "MAPPER";
    registration.post_message = PostMessageCallback();
    std::optional<Status> status;
    router_.RegisterSession(
        std::move(registration),
        base::BindLambdaForTesting(
            [&status](const Status& result) { status = result; }));

    ASSERT_EQ(2u, cdp_commands_.size());
    EXPECT_EQ("Runtime.enable", cdp_commands_[0].FindStr("method"));
    EXPECT_EQ("Runtime.addBinding", cdp_commands_[1].FindStr("method"));
    EXPECT_EQ("sendBidiResponse",
              cdp_commands_[1].FindStrByDottedPath("params.name"));
    for (const base::DictValue& command : cdp_commands_) {
      EXPECT_EQ(cdp_session_id, command.FindStr("sessionId"));
      EXPECT_GT(command.FindInt("id").value_or(0), 0);
    }

    // The registration completes when the binding is added.
    router_.OnCdpMessage(session_id, CdpResponse(cdp_session_id, 1));
    EXPECT_FALSE(status.has_value());
    router_.OnCdpMessage(session_id, CdpResponse(cdp_session_id, 2));
    ASSERT_TRUE(status.has_value());
    EXPECT_TRUE(status->IsOk()) << status->message();
    cdp_commands_.clear();
  }

  void RunUntilIdle() { base::RunLoop().RunUntilIdle(); }

  base::test::SingleThreadTaskEnvironment task_environment_;
  FakeHttpServer http_server_{"server"};
  std::vector<base::DictValue> cdp_commands_;
  std::vector<SessionCommandCall> new_session_calls_;
  std::vector<SessionCommandCall> end_session_calls_;
  BidiRouter router_;
};

}  // namespace

// Connect, command, response and close keep the FIFO order.
TEST_F(BidiRouterTest, WebSocketFifoOrder) {
  RegisterSession("SESSION", "CDP");

  router_.OnWebSocketRequest(&http_server_, 1, Request("/session/SESSION"));
  router_.OnWebSocketMessage(
      &http_server_, 1,
      R"({"id": 7, "method": "browsingContext.getTree", "params": {}})");

  // The router wraps the command and posts it to the transport without a
  // hop to the session thread.
  ASSERT_EQ(1u, cdp_commands_.size());
  EXPECT_EQ("Runtime.evaluate", cdp_commands_[0].FindStr("method"));
  EXPECT_EQ("CDP", cdp_commands_[0].FindStr("sessionId"));
  EXPECT_EQ(3, cdp_commands_[0].FindInt("id").value_or(0));
  base::DictValue bidi_command = ExtractBidiCommand(cdp_commands_[0]);
  EXPECT_EQ(7, bidi_command.FindInt("id").value_or(0));
  EXPECT_EQ("browsingContext.getTree", bidi_command.FindStr("method"));
  EXPECT_EQ("/1/chan", bidi_command.FindStr("goog:channel"));

  // The successful Runtime.evaluate response is dropped.
  router_.OnCdpMessage("SESSION", CdpResponse("CDP", 3));
  // The BiDi Mapper sends the BiDi response through the binding.
  router_.OnCdpMessage(
      "SESSION", BindingCalled("CDP",
                               R"({"id": 7, "type": "success", "result": {},
              "goog:channel": "/1/chan"})"));
  router_.UnregisterSession("SESSION");
  RunUntilIdle();

  EXPECT_THAT(
      http_server_.calls(),
      ElementsAre("server accept 1", "server send 1", "server close 1"));
  std::vector<base::DictValue> sent = http_server_.TakeSentMessages();
  ASSERT_EQ(1u, sent.size());
  EXPECT_EQ(7, sent[0].FindInt("id").value_or(0));
  EXPECT_EQ("success", sent[0].FindStr("type"));
  // The internal channel is removed.
  EXPECT_FALSE(sent[0].contains("goog:channel"));
}

TEST_F(BidiRouterTest, KeepsUserChannel) {
  RegisterSession("SESSION", "CDP");
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session/SESSION"));
  router_.OnWebSocketMessage(
      &http_server_, 1,
      R"({"id": 1, "method": "script.evaluate", "params": {},
          "goog:channel": "abc"})");

  ASSERT_EQ(1u, cdp_commands_.size());
  base::DictValue bidi_command = ExtractBidiCommand(cdp_commands_[0]);
  EXPECT_EQ("abc/1/chan", bidi_command.FindStr("goog:channel"));

  router_.OnCdpMessage(
      "SESSION", BindingCalled("CDP",
                               R"({"id": 1, "type": "success", "result": {},
              "goog:channel": "abc/1/chan"})"));
  RunUntilIdle();

  std::vector<base::DictValue> sent = http_server_.TakeSentMessages();
  ASSERT_EQ(1u, sent.size());
  EXPECT_EQ("abc", sent[0].FindStr("goog:channel"));
}

// The router keeps the number format of the BiDi Mapper payload.
TEST_F(BidiRouterTest, KeepsBidiNumberFormat) {
  RegisterSession("SESSION", "CDP");
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session/SESSION"));
  router_.OnCdpMessage(
      "SESSION",
      BindingCalled(
          "CDP",
          R"({"goog:channel": "abc/1/chan", "string_field": "some_String",
              "integer_field": 1, "float_field": 1.234})"));
  RunUntilIdle();

  ASSERT_EQ(1u, http_server_.sent_raw().size());
  EXPECT_EQ(
      "{\"float_field\":1.234,\"goog:channel\":\"abc\",\"integer_field\":1,"
      "\"string_field\":\"some_String\"}",
      http_server_.sent_raw()[0]);
}

// The messages with an unexpected channel do not reach the clients.
TEST_F(BidiRouterTest, DropsUnexpectedChannels) {
  RegisterSession("SESSION", "CDP");
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session/SESSION"));
  // No channel.
  router_.OnCdpMessage("SESSION", BindingCalled("CDP", R"({"data": "ok"})"));
  // Unexpected suffix.
  router_.OnCdpMessage(
      "SESSION",
      BindingCalled("CDP",
                    R"({"data": "ok", "goog:channel": "x/1/unexpected"})"));
  // No connection id.
  router_.OnCdpMessage(
      "SESSION",
      BindingCalled("CDP", R"({"data": "ok", "goog:channel": "unexpected"})"));
  // Unknown connection.
  router_.OnCdpMessage(
      "SESSION",
      BindingCalled("CDP", R"({"data": "ok", "goog:channel": "/5/chan"})"));
  RunUntilIdle();
  EXPECT_THAT(http_server_.sent_raw(), IsEmpty());
}

// The channel id routes the responses and the events of one session to the
// correct client.
TEST_F(BidiRouterTest, RoutesToCorrectClient) {
  FakeHttpServer other_server("other");
  RegisterSession("SESSION", "CDP");
  router_.OnWebSocketRequest(&http_server_, 5, Request("/session/SESSION"));
  // The connection ids of two HTTP servers can be equal.
  router_.OnWebSocketRequest(&other_server, 5, Request("/session/SESSION"));

  router_.OnWebSocketMessage(&http_server_, 5,
                             R"({"id": 1, "method": "a.b", "params": {}})");
  router_.OnWebSocketMessage(&other_server, 5,
                             R"({"id": 1, "method": "c.d", "params": {}})");
  ASSERT_EQ(2u, cdp_commands_.size());
  const std::string first_channel(ExtractBidiCommand(cdp_commands_[0])
                                      .FindStr("goog:channel")
                                      .value_or(""));
  const std::string second_channel(ExtractBidiCommand(cdp_commands_[1])
                                       .FindStr("goog:channel")
                                       .value_or(""));
  EXPECT_NE(first_channel, second_channel);

  // The second client receives its event first.
  router_.OnCdpMessage(
      "SESSION",
      BindingCalled("CDP", R"({"type": "event", "method": "c.e", "params": {},
                               "goog:channel": ")" +
                               second_channel + R"("})"));
  router_.OnCdpMessage(
      "SESSION",
      BindingCalled("CDP", R"({"id": 1, "type": "success", "result": {},
                               "goog:channel": ")" +
                               first_channel + R"("})"));
  RunUntilIdle();

  std::vector<base::DictValue> first_sent = http_server_.TakeSentMessages();
  ASSERT_EQ(1u, first_sent.size());
  EXPECT_EQ("success", first_sent[0].FindStr("type"));
  std::vector<base::DictValue> second_sent = other_server.TakeSentMessages();
  ASSERT_EQ(1u, second_sent.size());
  EXPECT_EQ("event", second_sent[0].FindStr("type"));

  // The close of one client does not affect the other client.
  router_.OnClose(&http_server_, 5);
  router_.OnCdpMessage(
      "SESSION",
      BindingCalled("CDP", R"({"type": "event", "method": "a.e", "params": {},
                               "goog:channel": ")" +
                               first_channel + R"("})"));
  router_.OnCdpMessage(
      "SESSION",
      BindingCalled("CDP", R"({"type": "event", "method": "c.e", "params": {},
                               "goog:channel": ")" +
                               second_channel + R"("})"));
  RunUntilIdle();
  EXPECT_THAT(http_server_.TakeSentMessages(), IsEmpty());
  EXPECT_EQ(1u, other_server.TakeSentMessages().size());

  router_.UnregisterSession("SESSION");
  RunUntilIdle();
  EXPECT_EQ("other close 5", other_server.calls().back());
  EXPECT_NE("server close 5", http_server_.calls().back());
}

TEST_F(BidiRouterTest, RejectsUnknownSessionAndBadPath) {
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session/UNKNOWN"));
  router_.OnWebSocketRequest(&http_server_, 2, Request("/wrong/path/here"));
  RunUntilIdle();
  EXPECT_THAT(http_server_.calls(),
              ElementsAre("server reject 1 400", "server reject 2 400"));
}

// The router handles session.status on the BiDi thread.
TEST_F(BidiRouterTest, SessionStatusWithoutSession) {
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session"));
  router_.OnWebSocketMessage(
      &http_server_, 1,
      R"({"id": 3, "method": "session.status", "params": {}})");
  RunUntilIdle();

  EXPECT_THAT(new_session_calls_, IsEmpty());
  EXPECT_THAT(end_session_calls_, IsEmpty());
  std::vector<base::DictValue> sent = http_server_.TakeSentMessages();
  ASSERT_EQ(1u, sent.size());
  EXPECT_EQ(3, sent[0].FindInt("id").value_or(0));
  EXPECT_EQ("success", sent[0].FindStr("type"));
  EXPECT_EQ(true, sent[0].FindBoolByDottedPath("result.ready"));
}

TEST_F(BidiRouterTest, SessionStatusWithSession) {
  RegisterSession("SESSION", "CDP");
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session/SESSION"));
  router_.OnWebSocketMessage(
      &http_server_, 1,
      R"({"id": 3, "method": "session.status", "params": {}})");
  RunUntilIdle();

  // The command does not go to the BiDi Mapper.
  EXPECT_THAT(cdp_commands_, IsEmpty());
  std::vector<base::DictValue> sent = http_server_.TakeSentMessages();
  ASSERT_EQ(1u, sent.size());
  EXPECT_EQ(false, sent[0].FindBoolByDottedPath("result.ready"));
}

TEST_F(BidiRouterTest, UnboundConnectionErrors) {
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session"));
  router_.OnWebSocketMessage(
      &http_server_, 1,
      R"({"id": 1, "method": "browsingContext.getTree", "params": {}})");
  router_.OnWebSocketMessage(
      &http_server_, 1, R"({"id": 2, "method": "abracadabra", "params": {}})");
  router_.OnWebSocketMessage(&http_server_, 1, "not a json");
  RunUntilIdle();

  std::vector<base::DictValue> sent = http_server_.TakeSentMessages();
  ASSERT_EQ(3u, sent.size());
  EXPECT_EQ("invalid session id", sent[0].FindStr("error"));
  EXPECT_EQ(1, sent[0].FindInt("id").value_or(0));
  EXPECT_EQ("unknown command", sent[1].FindStr("error"));
  EXPECT_EQ(2, sent[1].FindInt("id").value_or(0));
  EXPECT_EQ("invalid argument", sent[2].FindStr("error"));
}

// session.new goes to the command thread. The result binds the connection to
// the new session.
TEST_F(BidiRouterTest, SessionNew) {
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session"));
  router_.OnWebSocketMessage(
      &http_server_, 1,
      R"({"id": 1, "method": "session.new", "params": {"capabilities": {}}})");
  ASSERT_EQ(1u, new_session_calls_.size());
  EXPECT_EQ("", new_session_calls_[0].session_id);
  EXPECT_EQ("session.new", new_session_calls_[0].params.FindStr("method"));

  // The session thread registers the session, then the command returns.
  RegisterSession("SESSION", "CDP");
  base::DictValue result;
  result.Set("sessionId", "SESSION");
  new_session_calls_[0].callback.Run(
      Status{kOk}, std::make_unique<base::Value>(std::move(result)), "SESSION",
      true);
  RunUntilIdle();

  std::vector<base::DictValue> sent = http_server_.TakeSentMessages();
  ASSERT_EQ(1u, sent.size());
  EXPECT_EQ("success", sent[0].FindStr("type"));
  EXPECT_EQ("SESSION", sent[0].FindStrByDottedPath("result.sessionId"));

  // The connection is bound: the next command goes to the BiDi Mapper.
  router_.OnWebSocketMessage(
      &http_server_, 1,
      R"({"id": 2, "method": "browsingContext.getTree", "params": {}})");
  ASSERT_EQ(1u, cdp_commands_.size());
  EXPECT_EQ("Runtime.evaluate", cdp_commands_[0].FindStr("method"));
}

// The command thread reports a new session, but the router has no such
// session. The client receives an error, because it cannot use the session.
TEST_F(BidiRouterTest, SessionNewForUnregisteredSession) {
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session"));
  router_.OnWebSocketMessage(
      &http_server_, 1, R"({"id": 1, "method": "session.new", "params": {}})");
  ASSERT_EQ(1u, new_session_calls_.size());

  base::DictValue result;
  result.Set("sessionId", "SESSION");
  new_session_calls_[0].callback.Run(
      Status{kOk}, std::make_unique<base::Value>(std::move(result)), "SESSION",
      true);
  RunUntilIdle();

  std::vector<base::DictValue> sent = http_server_.TakeSentMessages();
  ASSERT_EQ(1u, sent.size());
  EXPECT_EQ(1, sent[0].FindInt("id").value_or(0));
  EXPECT_EQ("error", sent[0].FindStr("type"));
  EXPECT_EQ("session not created", sent[0].FindStr("error"));

  // The connection stays unbound.
  router_.OnWebSocketMessage(
      &http_server_, 1,
      R"({"id": 2, "method": "browsingContext.getTree", "params": {}})");
  RunUntilIdle();
  sent = http_server_.TakeSentMessages();
  ASSERT_EQ(1u, sent.size());
  EXPECT_EQ("invalid session id", sent[0].FindStr("error"));
}

// The teardown of the session starts before the command thread reports the
// new session to a second connection.
TEST_F(BidiRouterTest, SessionNewForEndingSession) {
  RegisterSession("SESSION", "CDP");
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session/SESSION"));
  router_.OnWebSocketRequest(&http_server_, 2, Request("/session"));
  router_.OnWebSocketMessage(
      &http_server_, 2, R"({"id": 1, "method": "session.new", "params": {}})");
  ASSERT_EQ(1u, new_session_calls_.size());
  // The first connection ends the session.
  router_.OnWebSocketMessage(
      &http_server_, 1, R"({"id": 9, "method": "session.end", "params": {}})");
  ASSERT_EQ(1u, end_session_calls_.size());

  new_session_calls_[0].callback.Run(
      Status{kOk}, std::make_unique<base::Value>(base::DictValue()), "SESSION",
      true);
  RunUntilIdle();

  std::vector<base::DictValue> sent = http_server_.TakeSentMessages();
  ASSERT_EQ(1u, sent.size());
  EXPECT_EQ(1, sent[0].FindInt("id").value_or(0));
  EXPECT_EQ("session not created", sent[0].FindStr("error"));
}

TEST_F(BidiRouterTest, SessionNewFailure) {
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session"));
  router_.OnWebSocketMessage(
      &http_server_, 1, R"({"id": 1, "method": "session.new", "params": {}})");
  ASSERT_EQ(1u, new_session_calls_.size());
  new_session_calls_[0].callback.Run(Status{kSessionNotCreated, "no browser"},
                                     nullptr, "", true);
  RunUntilIdle();

  std::vector<base::DictValue> sent = http_server_.TakeSentMessages();
  ASSERT_EQ(1u, sent.size());
  EXPECT_EQ("session not created", sent[0].FindStr("error"));

  // The connection stays unbound.
  router_.OnWebSocketMessage(
      &http_server_, 1,
      R"({"id": 2, "method": "browsingContext.getTree", "params": {}})");
  RunUntilIdle();
  sent = http_server_.TakeSentMessages();
  ASSERT_EQ(1u, sent.size());
  EXPECT_EQ("invalid session id", sent[0].FindStr("error"));
}

// session.end goes to the command thread. The client receives the response
// before the router closes the connection.
TEST_F(BidiRouterTest, SessionEnd) {
  RegisterSession("SESSION", "CDP");
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session/SESSION"));
  router_.OnWebSocketMessage(
      &http_server_, 1, R"({"id": 9, "method": "session.end", "params": {}})");
  ASSERT_EQ(1u, end_session_calls_.size());
  EXPECT_EQ("SESSION", end_session_calls_[0].session_id);
  // The command does not go to the BiDi Mapper.
  EXPECT_THAT(cdp_commands_, IsEmpty());

  // The session does not accept new commands and new connections.
  router_.OnWebSocketMessage(
      &http_server_, 1,
      R"({"id": 10, "method": "browsingContext.getTree", "params": {}})");
  router_.OnWebSocketRequest(&http_server_, 2, Request("/session/SESSION"));
  EXPECT_THAT(cdp_commands_, IsEmpty());

  // The pending responses of the BiDi Mapper still go to the client.
  router_.OnCdpMessage(
      "SESSION",
      BindingCalled("CDP",
                    R"({"type": "event", "method": "a.b", "params": {},
              "goog:channel": "/1/chan"})"));

  // The command thread reports the result, then it removes the session.
  end_session_calls_[0].callback.Run(
      Status{kOk}, std::make_unique<base::Value>(base::DictValue()), "SESSION",
      true);
  RunUntilIdle();
  router_.UnregisterSession("SESSION");
  RunUntilIdle();

  EXPECT_THAT(
      http_server_.calls(),
      ElementsAre("server accept 1", "server send 1", "server reject 2 400",
                  "server send 1", "server send 1", "server close 1"));
  std::vector<base::DictValue> sent = http_server_.TakeSentMessages();
  ASSERT_EQ(3u, sent.size());
  EXPECT_EQ("invalid session id", sent[0].FindStr("error"));
  EXPECT_EQ(10, sent[0].FindInt("id").value_or(0));
  EXPECT_EQ("event", sent[1].FindStr("type"));
  EXPECT_EQ("success", sent[2].FindStr("type"));
  EXPECT_EQ(9, sent[2].FindInt("id").value_or(0));

  // A message that arrives on the closed connection gets an error.
  router_.OnWebSocketMessage(
      &http_server_, 1,
      R"({"id": 11, "method": "browsingContext.getTree", "params": {}})");
  RunUntilIdle();
  sent = http_server_.TakeSentMessages();
  ASSERT_EQ(1u, sent.size());
  EXPECT_EQ("invalid session id", sent[0].FindStr("error"));
}

// The teardown aborts a Classic command. That command deletes the session, and
// the session is unregistered before session.end returns its result. The
// client still receives the response before the router closes the connection.
TEST_F(BidiRouterTest, SessionEndAnsweredOnUnregister) {
  RegisterSession("SESSION", "CDP");
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session/SESSION"));
  router_.OnWebSocketMessage(
      &http_server_, 1, R"({"id": 9, "method": "session.end", "params": {}})");
  ASSERT_EQ(1u, end_session_calls_.size());

  router_.UnregisterSession("SESSION");
  // The Quit command finds no session: the status is OK and there is no value.
  end_session_calls_[0].callback.Run(Status{kOk}, nullptr, "SESSION", true);
  RunUntilIdle();

  EXPECT_THAT(
      http_server_.calls(),
      ElementsAre("server accept 1", "server send 1", "server close 1"));
  std::vector<base::DictValue> sent = http_server_.TakeSentMessages();
  ASSERT_EQ(1u, sent.size());
  EXPECT_EQ("success", sent[0].FindStr("type"));
  EXPECT_EQ(9, sent[0].FindInt("id").value_or(0));
}

// A CDP error of Runtime.evaluate means that the BiDi Mapper did not receive
// the command. The client receives an error response.
TEST_F(BidiRouterTest, SurfacesCdpError) {
  RegisterSession("SESSION", "CDP");
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session/SESSION"));
  router_.OnWebSocketMessage(&http_server_, 1,
                             R"({"id": 4, "method": "a.b", "params": {}})");
  router_.OnWebSocketMessage(&http_server_, 1,
                             R"({"id": 5, "method": "c.d", "params": {}})");
  ASSERT_EQ(2u, cdp_commands_.size());

  router_.OnCdpMessage(
      "SESSION",
      R"({"id": 3, "error": {"code": -32000, "message": "Target closed"},
          "sessionId": "CDP"})");
  router_.OnCdpMessage("SESSION",
                       R"({"id": 4, "sessionId": "CDP", "result": {
          "result": {"type": "object", "description": "ReferenceError: x"},
          "exceptionDetails": {"text": "Uncaught"}}})");
  RunUntilIdle();

  std::vector<base::DictValue> sent = http_server_.TakeSentMessages();
  ASSERT_EQ(2u, sent.size());
  EXPECT_EQ("error", sent[0].FindStr("type"));
  EXPECT_EQ(4, sent[0].FindInt("id").value_or(0));
  EXPECT_NE(std::string::npos,
            sent[0].FindStr("message")->find("Target closed"));
  EXPECT_EQ("error", sent[1].FindStr("type"));
  EXPECT_EQ(5, sent[1].FindInt("id").value_or(0));
  EXPECT_NE(std::string::npos,
            sent[1].FindStr("message")->find("ReferenceError: x"));
}

// The session thread sends its own BiDi commands through the router.
TEST_F(BidiRouterTest, InternalCommand) {
  RegisterSession("SESSION", "CDP");
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session/SESSION"));

  base::DictValue command;
  command.Set("id", 1);
  command.Set("method", "session.new");
  command.Set("params", base::DictValue());
  command.Set("goog:channel", "/init-bidi-session");
  std::optional<Status> status;
  base::DictValue response;
  router_.SendInternalCommand(
      "SESSION", std::move(command),
      base::BindLambdaForTesting(
          [&](const Status& result, base::DictValue payload) {
            status = result;
            response = std::move(payload);
          }));

  ASSERT_EQ(1u, cdp_commands_.size());
  base::DictValue bidi_command = ExtractBidiCommand(cdp_commands_[0]);
  EXPECT_EQ("/init-bidi-session", bidi_command.FindStr("goog:channel"));
  EXPECT_FALSE(status.has_value());

  router_.OnCdpMessage(
      "SESSION",
      BindingCalled(
          "CDP",
          R"({"id": 1, "type": "success", "result": {"capabilities": {}},
              "goog:channel": "/init-bidi-session"})"));
  RunUntilIdle();

  ASSERT_TRUE(status.has_value());
  EXPECT_TRUE(status->IsOk()) << status->message();
  EXPECT_EQ("success", response.FindStr("type"));
  // The clients do not receive the internal response.
  EXPECT_THAT(http_server_.TakeSentMessages(), IsEmpty());
}

TEST_F(BidiRouterTest, InternalCommandFailsOnUnregister) {
  RegisterSession("SESSION", "CDP");
  base::DictValue command;
  command.Set("id", 1);
  command.Set("method", "session.end");
  command.Set("params", base::DictValue());
  command.Set("goog:channel", "/before-session-shutdown");
  std::optional<Status> status;
  router_.SendInternalCommand(
      "SESSION", std::move(command),
      base::BindLambdaForTesting(
          [&](const Status& result, base::DictValue payload) {
            status = result;
          }));
  EXPECT_FALSE(status.has_value());

  router_.UnregisterSession("SESSION");
  ASSERT_TRUE(status.has_value());
  EXPECT_TRUE(status->IsError());
}

TEST_F(BidiRouterTest, InternalCommandWithoutSession) {
  base::DictValue command;
  command.Set("id", 1);
  command.Set("method", "session.end");
  command.Set("params", base::DictValue());
  command.Set("goog:channel", "/before-session-shutdown");
  std::optional<Status> status;
  router_.SendInternalCommand(
      "UNKNOWN", std::move(command),
      base::BindLambdaForTesting(
          [&](const Status& result, base::DictValue payload) {
            status = result;
          }));
  ASSERT_TRUE(status.has_value());
  EXPECT_EQ(kInvalidSessionId, status->code());
}

TEST_F(BidiRouterTest, RegistrationFailsOnCdpError) {
  BidiSessionRegistration registration;
  registration.session_id = "SESSION";
  registration.cdp_session_id = "CDP";
  registration.post_message = PostMessageCallback();
  std::optional<Status> status;
  router_.RegisterSession(
      std::move(registration),
      base::BindLambdaForTesting(
          [&status](const Status& result) { status = result; }));
  ASSERT_EQ(2u, cdp_commands_.size());

  router_.OnCdpMessage("SESSION", CdpResponse("CDP", 1));
  router_.OnCdpMessage(
      "SESSION",
      R"({"id": 2, "error": {"code": -32001, "message": "Session not found"},
          "sessionId": "CDP"})");
  ASSERT_TRUE(status.has_value());
  EXPECT_TRUE(status->IsError());

  // The router removed the session. It does not accept WebSocket clients for
  // a session without the binding.
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session/SESSION"));
  RunUntilIdle();
  EXPECT_THAT(http_server_.calls(), ElementsAre("server reject 1 400"));
}

TEST_F(BidiRouterTest, RegistrationFailsOnRuntimeEnableError) {
  BidiSessionRegistration registration;
  registration.session_id = "SESSION";
  registration.cdp_session_id = "CDP";
  registration.post_message = PostMessageCallback();
  std::optional<Status> status;
  router_.RegisterSession(
      std::move(registration),
      base::BindLambdaForTesting(
          [&status](const Status& result) { status = result; }));
  ASSERT_EQ(2u, cdp_commands_.size());

  router_.OnCdpMessage(
      "SESSION",
      R"({"id": 1, "error": {"code": -32001, "message": "Session not found"},
          "sessionId": "CDP"})");
  ASSERT_TRUE(status.has_value());
  EXPECT_TRUE(status->IsError());
  // The response of Runtime.addBinding arrives for a removed session.
  router_.OnCdpMessage("SESSION", CdpResponse("CDP", 2));

  router_.OnWebSocketRequest(&http_server_, 1, Request("/session/SESSION"));
  RunUntilIdle();
  EXPECT_THAT(http_server_.calls(), ElementsAre("server reject 1 400"));
}

// A channel has one waiter. The router does not drop the callback of the
// first command silently.
TEST_F(BidiRouterTest, SecondInternalCommandFailsFirstInSameChannel) {
  RegisterSession("SESSION", "CDP");
  std::optional<Status> first_status;
  std::optional<Status> second_status;
  router_.SendInternalCommand(
      "SESSION", InternalCommand(1),
      base::BindLambdaForTesting(
          [&](const Status& result, base::DictValue payload) {
            first_status = result;
          }));
  EXPECT_FALSE(first_status.has_value());

  router_.SendInternalCommand(
      "SESSION", InternalCommand(2),
      base::BindLambdaForTesting(
          [&](const Status& result, base::DictValue payload) {
            second_status = result;
          }));
  ASSERT_TRUE(first_status.has_value());
  EXPECT_TRUE(first_status->IsError());
  EXPECT_FALSE(second_status.has_value());

  // A late CDP error of the first command does not fail the second command.
  ASSERT_EQ(2u, cdp_commands_.size());
  EXPECT_EQ(3, cdp_commands_[0].FindInt("id").value_or(0));
  router_.OnCdpMessage(
      "SESSION",
      R"({"id": 3, "error": {"code": -32000, "message": "Target closed"},
          "sessionId": "CDP"})");
  EXPECT_FALSE(second_status.has_value());

  // A CDP error of the second command fails the second command.
  router_.OnCdpMessage(
      "SESSION",
      R"({"id": 4, "error": {"code": -32000, "message": "Target closed"},
          "sessionId": "CDP"})");
  ASSERT_TRUE(second_status.has_value());
  EXPECT_TRUE(second_status->IsError());
}

// The destruction of the router gives an error to each pending callback.
TEST_F(BidiRouterTest, DestructionFailsPendingCallbacks) {
  auto router = std::make_unique<BidiRouter>(
      base::SingleThreadTaskRunner::GetCurrentDefault());
  BidiSessionRegistration registration;
  registration.session_id = "PENDING";
  registration.cdp_session_id = "CDP1";
  registration.post_message = PostMessageCallback();
  std::optional<Status> setup_status;
  router->RegisterSession(std::move(registration),
                          base::BindLambdaForTesting([&](const Status& result) {
                            setup_status = result;
                          }));

  registration = BidiSessionRegistration();
  registration.session_id = "READY";
  registration.cdp_session_id = "CDP2";
  registration.post_message = PostMessageCallback();
  router->RegisterSession(std::move(registration), base::DoNothing());
  router->OnCdpMessage("READY", CdpResponse("CDP2", 1));
  router->OnCdpMessage("READY", CdpResponse("CDP2", 2));
  std::optional<Status> command_status;
  router->SendInternalCommand(
      "READY", InternalCommand(1),
      base::BindLambdaForTesting(
          [&](const Status& result, base::DictValue payload) {
            command_status = result;
          }));
  EXPECT_FALSE(setup_status.has_value());
  EXPECT_FALSE(command_status.has_value());

  router.reset();
  ASSERT_TRUE(setup_status.has_value());
  EXPECT_TRUE(setup_status->IsError());
  ASSERT_TRUE(command_status.has_value());
  EXPECT_TRUE(command_status->IsError());
}

// The messages of an unregistered session are dropped.
TEST_F(BidiRouterTest, IgnoresCdpMessagesAfterUnregister) {
  RegisterSession("SESSION", "CDP");
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session/SESSION"));
  router_.UnregisterSession("SESSION");
  router_.OnCdpMessage(
      "SESSION",
      BindingCalled("CDP",
                    R"({"type": "event", "method": "a.b", "params": {},
              "goog:channel": "/1/chan"})"));
  RunUntilIdle();
  EXPECT_THAT(http_server_.TakeSentMessages(), IsEmpty());
  EXPECT_THAT(http_server_.calls(),
              ElementsAre("server accept 1", "server close 1"));
}

// The JSON parser reads an "id" above INT32_MAX as a double. The response of
// ChromeDriver itself must contain the id without a fraction.
TEST_F(BidiRouterTest, LargeCommandIdKeepsIntegerFormat) {
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session"));
  router_.OnWebSocketMessage(
      &http_server_, 1,
      R"({"id": 3000000000, "method": "session.status", "params": {}})");
  router_.OnWebSocketMessage(
      &http_server_, 1,
      R"({"id": 3000000001, "method": "script.evaluate", "params": {}})");
  RunUntilIdle();

  // A success response and an error response.
  ASSERT_EQ(2u, http_server_.sent_raw().size());
  EXPECT_NE(std::string::npos,
            http_server_.sent_raw()[0].find("\"id\":3000000000,"));
  EXPECT_NE(std::string::npos,
            http_server_.sent_raw()[1].find("\"id\":3000000001,"));
  EXPECT_EQ(std::string::npos, http_server_.sent_raw()[0].find("3000000000.0"));
  EXPECT_EQ(std::string::npos, http_server_.sent_raw()[1].find("3000000001.0"));
}

TEST_F(BidiRouterTest, HandleUserPromptOnUnboundConnection) {
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session"));
  router_.OnWebSocketMessage(
      &http_server_, 1,
      R"({"id": 1, "method": "browsingContext.handleUserPrompt",
          "params": {}})");
  // The name with the old typo is not a known command.
  router_.OnWebSocketMessage(
      &http_server_, 1,
      R"({"id": 2, "method": "browsingContext.handleUserPropmpt",
          "params": {}})");
  RunUntilIdle();

  std::vector<base::DictValue> sent = http_server_.TakeSentMessages();
  ASSERT_EQ(2u, sent.size());
  EXPECT_EQ("invalid session id", sent[0].FindStr("error"));
  EXPECT_EQ("unknown command", sent[1].FindStr("error"));
}

// A connection has one session. The router rejects a second session.new while
// the first one has no result.
TEST_F(BidiRouterTest, RejectsSecondSessionNewWhileFirstIsPending) {
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session"));
  router_.OnWebSocketMessage(
      &http_server_, 1, R"({"id": 1, "method": "session.new", "params": {}})");
  router_.OnWebSocketMessage(
      &http_server_, 1, R"({"id": 2, "method": "session.new", "params": {}})");
  RunUntilIdle();

  // Only the first command goes to the command thread.
  ASSERT_EQ(1u, new_session_calls_.size());
  std::vector<base::DictValue> sent = http_server_.TakeSentMessages();
  ASSERT_EQ(1u, sent.size());
  EXPECT_EQ(2, sent[0].FindInt("id").value_or(0));
  EXPECT_EQ("session not created", sent[0].FindStr("error"));

  // After the result of the first command the connection accepts a new one.
  new_session_calls_[0].callback.Run(Status{kSessionNotCreated, "no browser"},
                                     nullptr, "", true);
  RunUntilIdle();
  router_.OnWebSocketMessage(
      &http_server_, 1, R"({"id": 3, "method": "session.new", "params": {}})");
  EXPECT_EQ(2u, new_session_calls_.size());
}

TEST_F(BidiRouterTest, CloseBeforeSessionNewResult) {
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session"));
  router_.OnWebSocketMessage(
      &http_server_, 1, R"({"id": 1, "method": "session.new", "params": {}})");
  ASSERT_EQ(1u, new_session_calls_.size());
  router_.OnClose(&http_server_, 1);

  new_session_calls_[0].callback.Run(
      Status{kOk}, std::make_unique<base::Value>(base::DictValue()), "SESSION",
      true);
  RunUntilIdle();
  // The router has no connection for the response.
  EXPECT_THAT(http_server_.TakeSentMessages(), IsEmpty());
}

TEST_F(BidiRouterTest, CloseBeforeSessionEndResult) {
  RegisterSession("SESSION", "CDP");
  router_.OnWebSocketRequest(&http_server_, 1, Request("/session/SESSION"));
  router_.OnWebSocketMessage(
      &http_server_, 1, R"({"id": 9, "method": "session.end", "params": {}})");
  ASSERT_EQ(1u, end_session_calls_.size());
  router_.OnClose(&http_server_, 1);

  end_session_calls_[0].callback.Run(
      Status{kOk}, std::make_unique<base::Value>(base::DictValue()), "SESSION",
      true);
  router_.UnregisterSession("SESSION");
  RunUntilIdle();
  EXPECT_THAT(http_server_.TakeSentMessages(), IsEmpty());
  EXPECT_THAT(http_server_.calls(), ElementsAre("server accept 1"));
}

TEST_F(BidiRouterTest, InternalCommandValidation) {
  RegisterSession("SESSION", "CDP");
  auto send = [&](base::DictValue command) {
    std::optional<Status> status;
    router_.SendInternalCommand(
        "SESSION", std::move(command),
        base::BindLambdaForTesting(
            [&](const Status& result, base::DictValue payload) {
              status = result;
            }));
    return status;
  };

  base::DictValue no_id = InternalCommand(1);
  no_id.Remove("id");
  base::DictValue string_id = InternalCommand(1);
  string_id.Set("id", "1");
  base::DictValue no_channel = InternalCommand(1);
  no_channel.Remove("goog:channel");
  base::DictValue bad_channel = InternalCommand(1);
  bad_channel.Set("goog:channel", "internal");
  base::DictValue client_channel = InternalCommand(1);
  client_channel.Set("goog:channel", "/1/chan");

  for (base::DictValue* command :
       {&no_id, &string_id, &no_channel, &bad_channel, &client_channel}) {
    std::optional<Status> status = send(std::move(*command));
    // The router rejects the command immediately.
    ASSERT_TRUE(status.has_value());
    EXPECT_TRUE(status->IsError());
  }
  // The router sent no command to the BiDi Mapper.
  EXPECT_THAT(cdp_commands_, IsEmpty());
}

// The command has a double "id", and the JSON parser reads the "id" of the
// response as an integer. The router compares the ids as numbers.
TEST_F(BidiRouterTest, InternalCommandWithDoubleId) {
  RegisterSession("SESSION", "CDP");
  base::DictValue command = InternalCommand(1);
  command.Set("id", 1.0);
  std::optional<Status> status;
  router_.SendInternalCommand(
      "SESSION", std::move(command),
      base::BindLambdaForTesting(
          [&](const Status& result, base::DictValue payload) {
            status = result;
          }));
  EXPECT_FALSE(status.has_value());

  router_.OnCdpMessage("SESSION",
                       BindingCalled("CDP", R"({"id": 1, "type": "success",
              "result": {}, "goog:channel": "/internal"})"));
  ASSERT_TRUE(status.has_value());
  EXPECT_TRUE(status->IsOk()) << status->message();
}

// The callback of a replaced command removes the session. The router must not
// use the session after it runs the callback.
TEST_F(BidiRouterTest, ReplacedInternalCallbackCanUnregisterSession) {
  RegisterSession("SESSION", "CDP");
  std::optional<Status> first_status;
  std::optional<Status> second_status;
  router_.SendInternalCommand(
      "SESSION", InternalCommand(1),
      base::BindLambdaForTesting(
          [&](const Status& result, base::DictValue payload) {
            first_status = result;
            router_.UnregisterSession("SESSION");
          }));
  router_.SendInternalCommand(
      "SESSION", InternalCommand(2),
      base::BindLambdaForTesting(
          [&](const Status& result, base::DictValue payload) {
            second_status = result;
          }));

  ASSERT_TRUE(first_status.has_value());
  EXPECT_TRUE(first_status->IsError());
  // The removal of the session gives an error to the second command too.
  ASSERT_TRUE(second_status.has_value());
  EXPECT_EQ(kInvalidSessionId, second_status->code());
  // The router posted the second command before it ran the callback.
  EXPECT_EQ(2u, cdp_commands_.size());
}

// The callback of a stale registration destroys the router. The router must
// not use its members after it runs the callback.
TEST_F(BidiRouterTest, StaleRegistrationCallbackCanDestroyRouter) {
  auto router = std::make_unique<BidiRouter>(
      base::SingleThreadTaskRunner::GetCurrentDefault());
  BidiSessionRegistration registration;
  registration.session_id = "SESSION";
  registration.cdp_session_id = "CDP1";
  registration.post_message = PostMessageCallback();
  router->RegisterSession(std::move(registration),
                          base::BindLambdaForTesting(
                              [&](const Status& result) { router.reset(); }));

  // The second registration of the same session removes the first one.
  registration = BidiSessionRegistration();
  registration.session_id = "SESSION";
  registration.cdp_session_id = "CDP2";
  registration.post_message = PostMessageCallback();
  std::optional<Status> second_status;
  router->RegisterSession(std::move(registration),
                          base::BindLambdaForTesting([&](const Status& result) {
                            second_status = result;
                          }));

  EXPECT_FALSE(router);
  ASSERT_TRUE(second_status.has_value());
  EXPECT_TRUE(second_status->IsError());
}

// An invalid handle is safe to use.
TEST(BidiRouterHandleTest, InvalidHandle) {
  BidiRouterHandle handle;
  EXPECT_FALSE(handle.IsValid());
  handle.UnregisterSession("SESSION");
  handle.OnClose(nullptr, 1);
  handle.CreateCdpMessageCallback("SESSION").Run("{}");
}

namespace {

// Tests the blocking methods of BidiRouterHandle. The main thread of the test
// is the BiDi thread: it owns the router and the fake transport. A second
// thread is the session thread: it calls the blocking methods.
class BidiRouterHandleThreadTest : public testing::Test {
 protected:
  BidiRouterHandleThreadTest()
      : router_(std::make_unique<BidiRouter>(
            base::SingleThreadTaskRunner::GetCurrentDefault())),
        handle_(base::SingleThreadTaskRunner::GetCurrentDefault(),
                router_->GetWeakPtr()),
        session_thread_("FakeSessionThread") {}

  void SetUp() override { ASSERT_TRUE(session_thread_.Start()); }

  // The fake transport. The router calls it on the BiDi thread.
  void OnCdpCommand(std::string message) {
    base::DictValue command = ParseDict(message);
    const int id = command.FindInt("id").value_or(0);
    const std::string method(command.FindStr("method").value_or(""));
    if (method == "Runtime.evaluate") {
      if (close_transport_on_bidi_command_) {
        transport_closed_.Set();
      }
      if (destroy_router_on_bidi_command_) {
        PostToBidiThread(
            base::BindOnce(&BidiRouterHandleThreadTest::DestroyRouter,
                           base::Unretained(this)));
      } else if (answer_bidi_commands_) {
        base::DictValue bidi_command = ExtractBidiCommand(command);
        base::DictValue response;
        response.Set("id", bidi_command.Find("id")->Clone());
        response.Set("type", "success");
        response.Set("result", base::DictValue());
        response.Set("goog:channel", *bidi_command.FindStr("goog:channel"));
        PostCdpMessage(
            BindingCalled(kCdpSessionId, base::WriteJson(response).value()));
      }
      return;
    }
    // A setup command of the registration.
    if (close_transport_on_setup_command_) {
      transport_closed_.Set();
    }
    if (destroy_router_on_setup_command_) {
      PostToBidiThread(base::BindOnce(
          &BidiRouterHandleThreadTest::DestroyRouter, base::Unretained(this)));
    } else if (answer_setup_commands_) {
      PostCdpMessage(CdpResponse(kCdpSessionId, id));
    }
  }

  BidiSessionRegistration CreateRegistration() {
    BidiSessionRegistration registration;
    registration.session_id = kSessionId;
    registration.cdp_session_id = kCdpSessionId;
    registration.mapper_target_id = "MAPPER";
    registration.post_message = base::BindRepeating(
        &BidiRouterHandleThreadTest::OnCdpCommand, base::Unretained(this));
    return registration;
  }

  // Runs `blocking_call` on the session thread. The BiDi thread runs its
  // tasks until the call returns.
  void RunOnSessionThread(base::OnceClosure blocking_call) {
    base::RunLoop run_loop;
    session_thread_.task_runner()->PostTaskAndReply(
        FROM_HERE, std::move(blocking_call), run_loop.QuitClosure());
    run_loop.Run();
  }

  Status RegisterSessionOnSessionThread(base::TimeDelta timeout) {
    Status status{kOk};
    RunOnSessionThread(base::BindLambdaForTesting([&]() {
      status = handle_.RegisterSession(CreateRegistration(), Timeout(timeout),
                                       IsConnectedCallback());
    }));
    return status;
  }

  Status SendInternalCommandOnSessionThread(base::TimeDelta timeout,
                                            base::DictValue* response) {
    Status status{kOk};
    RunOnSessionThread(base::BindLambdaForTesting([&]() {
      status = handle_.SendInternalCommand(kSessionId, InternalCommand(1),
                                           Timeout(timeout),
                                           IsConnectedCallback(), response);
    }));
    return status;
  }

  // Sends a command for the session on the BiDi thread and returns its
  // status. The status is kInvalidSessionId if the router has no such
  // session, and kOk if the command waits for its response.
  Status SendInternalCommandOnBidiThread() {
    bidi_thread_command_status_.reset();
    router_->SendInternalCommand(
        kSessionId, InternalCommand(1),
        base::BindLambdaForTesting(
            [this](const Status& result, base::DictValue payload) {
              bidi_thread_command_status_ = result;
            }));
    return bidi_thread_command_status_.value_or(Status{kOk});
  }

  void DestroyRouter() { router_.reset(); }

  // The session thread calls this callback while it waits for the router.
  BidiRouterHandle::IsConnectedCallback IsConnectedCallback() {
    return base::BindRepeating(
        [](const base::AtomicFlag* transport_closed) {
          return !transport_closed->IsSet();
        },
        base::Unretained(&transport_closed_));
  }

  static constexpr char kSessionId[] = "SESSION";
  static constexpr char kCdpSessionId[] = "CDP";
  // A time that the tests never wait completely.
  static constexpr base::TimeDelta kLongTimeout = base::Minutes(5);
  static constexpr base::TimeDelta kShortTimeout = base::Milliseconds(50);

  base::test::SingleThreadTaskEnvironment task_environment_;
  // The router can run the callback of SendInternalCommandOnBidiThread() in
  // its destructor. Thus this member is before `router_`.
  std::optional<Status> bidi_thread_command_status_;
  std::unique_ptr<BidiRouter> router_;
  BidiRouterHandle handle_;
  base::Thread session_thread_;
  bool answer_setup_commands_ = true;
  bool answer_bidi_commands_ = true;
  bool destroy_router_on_setup_command_ = false;
  bool destroy_router_on_bidi_command_ = false;
  bool close_transport_on_setup_command_ = false;
  bool close_transport_on_bidi_command_ = false;
  // The BiDi thread sets the flag, and the session thread reads it.
  base::AtomicFlag transport_closed_;

 private:
  void PostToBidiThread(base::OnceClosure task) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, std::move(task));
  }

  // Gives a CDP message to the router in a new task, as the reader thread of
  // the transport does.
  void PostCdpMessage(std::string message) {
    PostToBidiThread(
        base::BindOnce(&BidiRouterHandleThreadTest::DeliverCdpMessage,
                       base::Unretained(this), std::move(message)));
  }

  void DeliverCdpMessage(std::string message) {
    if (router_) {
      router_->OnCdpMessage(kSessionId, std::move(message));
    }
  }
};

}  // namespace

TEST_F(BidiRouterHandleThreadTest, RegisterSession) {
  Status status = RegisterSessionOnSessionThread(kLongTimeout);
  EXPECT_TRUE(status.IsOk()) << status.message();

  // The router has the session: it accepts a command for it.
  answer_bidi_commands_ = false;
  EXPECT_TRUE(SendInternalCommandOnBidiThread().IsOk());
}

TEST_F(BidiRouterHandleThreadTest, RegisterSessionTimeout) {
  answer_setup_commands_ = false;
  Status status = RegisterSessionOnSessionThread(kShortTimeout);
  EXPECT_EQ(kTimeout, status.code());

  // The handle removed the session of the incomplete registration.
  EXPECT_EQ(kInvalidSessionId, SendInternalCommandOnBidiThread().code());
}

TEST_F(BidiRouterHandleThreadTest, RegisterSessionFailsOnRouterDestruction) {
  destroy_router_on_setup_command_ = true;
  Status status = RegisterSessionOnSessionThread(kLongTimeout);
  EXPECT_FALSE(router_);
  // The session thread did not wait for the timeout.
  EXPECT_TRUE(status.IsError());
  EXPECT_NE(kTimeout, status.code());
}

TEST_F(BidiRouterHandleThreadTest, RegisterSessionFailsWithoutRouter) {
  DestroyRouter();
  // The BiDi thread drops the task of the handle.
  Status status = RegisterSessionOnSessionThread(kLongTimeout);
  EXPECT_TRUE(status.IsError());
  EXPECT_NE(kTimeout, status.code());
}

TEST_F(BidiRouterHandleThreadTest, SendInternalCommand) {
  ASSERT_TRUE(RegisterSessionOnSessionThread(kLongTimeout).IsOk());
  base::DictValue response;
  Status status = SendInternalCommandOnSessionThread(kLongTimeout, &response);
  EXPECT_TRUE(status.IsOk()) << status.message();
  EXPECT_EQ("success", response.FindStr("type"));
  EXPECT_EQ(1, response.FindInt("id").value_or(0));
}

TEST_F(BidiRouterHandleThreadTest, SendInternalCommandTimeout) {
  ASSERT_TRUE(RegisterSessionOnSessionThread(kLongTimeout).IsOk());
  answer_bidi_commands_ = false;
  base::DictValue response;
  Status status = SendInternalCommandOnSessionThread(kShortTimeout, &response);
  EXPECT_EQ(kTimeout, status.code());
}

TEST_F(BidiRouterHandleThreadTest,
       SendInternalCommandFailsOnRouterDestruction) {
  ASSERT_TRUE(RegisterSessionOnSessionThread(kLongTimeout).IsOk());
  destroy_router_on_bidi_command_ = true;
  base::DictValue response;
  Status status = SendInternalCommandOnSessionThread(kLongTimeout, &response);
  EXPECT_FALSE(router_);
  // The session thread did not wait for the timeout.
  EXPECT_TRUE(status.IsError());
  EXPECT_NE(kTimeout, status.code());
}

TEST_F(BidiRouterHandleThreadTest, RegisterSessionFailsOnTransportClose) {
  answer_setup_commands_ = false;
  close_transport_on_setup_command_ = true;
  Status status = RegisterSessionOnSessionThread(kLongTimeout);
  // The session thread did not wait for the timeout.
  EXPECT_EQ(kDisconnected, status.code());

  // The handle removed the session of the incomplete registration.
  EXPECT_EQ(kInvalidSessionId, SendInternalCommandOnBidiThread().code());
}

TEST_F(BidiRouterHandleThreadTest, SendInternalCommandFailsOnTransportClose) {
  ASSERT_TRUE(RegisterSessionOnSessionThread(kLongTimeout).IsOk());
  answer_bidi_commands_ = false;
  close_transport_on_bidi_command_ = true;
  base::DictValue response;
  Status status = SendInternalCommandOnSessionThread(kLongTimeout, &response);
  // The session thread did not wait for the timeout.
  EXPECT_EQ(kDisconnected, status.code());
}

TEST_F(BidiRouterHandleThreadTest, SendInternalCommandFailsWithoutRouter) {
  DestroyRouter();
  base::DictValue response;
  Status status = SendInternalCommandOnSessionThread(kLongTimeout, &response);
  EXPECT_TRUE(status.IsError());
  EXPECT_NE(kTimeout, status.code());
}

// The IO thread and the command thread use the non-blocking methods of the
// handle. Each method posts a task to the BiDi thread.
TEST_F(BidiRouterHandleThreadTest, WebSocketCallsFromOtherThread) {
  FakeHttpServer http_server("server");
  RunOnSessionThread(base::BindLambdaForTesting([&]() {
    handle_.OnWebSocketRequest(&http_server, 1, Request("/session"));
    handle_.OnWebSocketMessage(
        &http_server, 1,
        R"({"id": 1, "method": "session.status", "params": {}})");
    handle_.OnClose(&http_server, 1);
    // The connection is closed. The router has no channel for this message.
    handle_.OnWebSocketMessage(
        &http_server, 1,
        R"({"id": 2, "method": "session.status", "params": {}})");
  }));
  base::RunLoop().RunUntilIdle();

  EXPECT_THAT(http_server.calls(),
              ElementsAre("server accept 1", "server send 1", "server send 1"));
  std::vector<base::DictValue> sent = http_server.TakeSentMessages();
  ASSERT_EQ(2u, sent.size());
  EXPECT_EQ("success", sent[0].FindStr("type"));
  EXPECT_EQ("invalid session id", sent[1].FindStr("error"));
}

TEST_F(BidiRouterHandleThreadTest, CdpMessageAndUnregisterFromOtherThread) {
  ASSERT_TRUE(RegisterSessionOnSessionThread(kLongTimeout).IsOk());
  FakeHttpServer http_server("server");
  RunOnSessionThread(base::BindLambdaForTesting([&]() {
    handle_.OnWebSocketRequest(&http_server, 1, Request("/session/SESSION"));
    // The reader thread of the transport uses this callback.
    handle_.CreateCdpMessageCallback(kSessionId)
        .Run(BindingCalled(
            kCdpSessionId,
            R"({"type": "event", "method": "log.entryAdded", "params": {},
                "goog:channel": "/1/chan"})"));
    handle_.UnregisterSession(kSessionId);
  }));
  base::RunLoop().RunUntilIdle();

  EXPECT_THAT(
      http_server.calls(),
      ElementsAre("server accept 1", "server send 1", "server close 1"));
  std::vector<base::DictValue> sent = http_server.TakeSentMessages();
  ASSERT_EQ(1u, sent.size());
  EXPECT_EQ("log.entryAdded", sent[0].FindStr("method"));
  // The handle removed the session from the router.
  EXPECT_EQ(kInvalidSessionId, SendInternalCommandOnBidiThread().code());
}
