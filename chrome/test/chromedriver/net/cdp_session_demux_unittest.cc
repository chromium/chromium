// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/chromedriver/net/cdp_session_demux.h"

#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

SyncWebSocket::MessageCallback AppendTo(std::vector<std::string>* messages) {
  return base::BindLambdaForTesting(
      [messages](std::string message) { messages->push_back(message); });
}

}  // namespace

TEST(DetermineRecipientTest, ReadsSessionId) {
  const internal::RecipientInfo info = internal::DetermineRecipient(
      R"({"method": "Runtime.bindingCalled", "sessionId": "CLIENT"})");
  EXPECT_TRUE(info.send_to_chromedriver);
  EXPECT_EQ("CLIENT", info.cdp_session_id);
}

TEST(DetermineRecipientTest, NoSessionId) {
  const internal::RecipientInfo info =
      internal::DetermineRecipient(R"({"id": 1, "result": {}})");
  EXPECT_TRUE(info.send_to_chromedriver);
  EXPECT_EQ("", info.cdp_session_id);
}

TEST(DetermineRecipientTest, ClientCommandIdIsNotForChromeDriver) {
  const internal::RecipientInfo info = internal::DetermineRecipient(
      R"({"id": -1, "result": {}, "sessionId": "PAGE"})");
  EXPECT_FALSE(info.send_to_chromedriver);
  EXPECT_EQ("PAGE", info.cdp_session_id);
}

TEST(DetermineRecipientTest, InvalidJsonGoesToChromeDriver) {
  const internal::RecipientInfo info =
      internal::DetermineRecipient("not a json");
  EXPECT_TRUE(info.send_to_chromedriver);
  EXPECT_EQ("", info.cdp_session_id);
}

TEST(CdpSessionDemuxTest, RoutesRegisteredSessionToHandler) {
  CdpSessionDemux demux;
  std::vector<std::string> client_messages;
  demux.RegisterHandler("CLIENT", AppendTo(&client_messages));

  const std::string event =
      R"({"method": "Runtime.bindingCalled", "sessionId": "CLIENT"})";
  std::string message = event;
  EXPECT_EQ(CdpSessionDemux::Recipient::kCdpSessionHandler,
            demux.Route(message));
  ASSERT_EQ(1u, client_messages.size());
  EXPECT_EQ(event, client_messages[0]);

  // The response of the registered session goes to the handler too, with any
  // command id.
  const std::string response =
      R"({"id": 7, "result": {}, "sessionId": "CLIENT"})";
  message = response;
  EXPECT_EQ(CdpSessionDemux::Recipient::kCdpSessionHandler,
            demux.Route(message));
  ASSERT_EQ(2u, client_messages.size());
  EXPECT_EQ(response, client_messages[1]);
}

TEST(CdpSessionDemuxTest, OtherSessionsGoToChromeDriver) {
  CdpSessionDemux demux;
  std::vector<std::string> client_messages;
  demux.RegisterHandler("CLIENT", AppendTo(&client_messages));

  const std::string page_event =
      R"({"method": "Page.loadEventFired", "sessionId": "PAGE"})";
  std::string message = page_event;
  EXPECT_EQ(CdpSessionDemux::Recipient::kChromeDriver, demux.Route(message));
  // The message is not consumed.
  EXPECT_EQ(page_event, message);

  message = R"({"id": 3, "result": {}})";
  EXPECT_EQ(CdpSessionDemux::Recipient::kChromeDriver, demux.Route(message));

  message = R"({"id": -3, "result": {}})";
  EXPECT_EQ(CdpSessionDemux::Recipient::kNone, demux.Route(message));

  EXPECT_TRUE(client_messages.empty());
}

TEST(CdpSessionDemuxTest, UnregisteredSessionGoesToChromeDriver) {
  CdpSessionDemux demux;
  std::vector<std::string> client_messages;
  demux.RegisterHandler("CLIENT", AppendTo(&client_messages));
  demux.UnregisterHandler("CLIENT");

  std::string message =
      R"({"method": "Runtime.bindingCalled", "sessionId": "CLIENT"})";
  EXPECT_EQ(CdpSessionDemux::Recipient::kChromeDriver, demux.Route(message));
  EXPECT_TRUE(client_messages.empty());
}

// Route() runs the handler without the lock of the demux. Thus a handler can
// call the demux.
TEST(CdpSessionDemuxTest, RunsHandlerWithoutLock) {
  CdpSessionDemux demux;
  int call_count = 0;
  // The handler removes its own registration. That call takes the lock of the
  // demux. Thus the test does not complete if Route() holds the lock during
  // the call of the handler.
  demux.RegisterHandler("CLIENT",
                        base::BindLambdaForTesting([&](std::string message) {
                          ++call_count;
                          demux.UnregisterHandler("CLIENT");
                        }));

  const std::string event =
      R"({"method": "Runtime.bindingCalled", "sessionId": "CLIENT"})";
  std::string message = event;
  EXPECT_EQ(CdpSessionDemux::Recipient::kCdpSessionHandler,
            demux.Route(message));
  EXPECT_EQ(1, call_count);

  // The registration is removed.
  message = event;
  EXPECT_EQ(CdpSessionDemux::Recipient::kChromeDriver, demux.Route(message));
  EXPECT_EQ(1, call_count);
}

TEST(CdpSessionDemuxTest, HandlerCanRegisterHandler) {
  CdpSessionDemux demux;
  std::vector<std::string> other_messages;
  demux.RegisterHandler(
      "CLIENT", base::BindLambdaForTesting([&](std::string message) {
        demux.RegisterHandler("OTHER", AppendTo(&other_messages));
      }));

  std::string message =
      R"({"method": "Runtime.bindingCalled", "sessionId": "CLIENT"})";
  EXPECT_EQ(CdpSessionDemux::Recipient::kCdpSessionHandler,
            demux.Route(message));

  message = R"({"method": "Page.loadEventFired", "sessionId": "OTHER"})";
  EXPECT_EQ(CdpSessionDemux::Recipient::kCdpSessionHandler,
            demux.Route(message));
  EXPECT_EQ(1u, other_messages.size());
}

TEST(CdpSessionDemuxTest, ClearHandlersRemovesAllHandlers) {
  CdpSessionDemux demux;
  std::vector<std::string> client_messages;
  std::vector<std::string> other_messages;
  demux.RegisterHandler("CLIENT", AppendTo(&client_messages));
  demux.RegisterHandler("OTHER", AppendTo(&other_messages));

  demux.ClearHandlers();

  std::string message =
      R"({"method": "Runtime.bindingCalled", "sessionId": "CLIENT"})";
  EXPECT_EQ(CdpSessionDemux::Recipient::kChromeDriver, demux.Route(message));
  message = R"({"method": "Page.loadEventFired", "sessionId": "OTHER"})";
  EXPECT_EQ(CdpSessionDemux::Recipient::kChromeDriver, demux.Route(message));
  EXPECT_TRUE(client_messages.empty());
  EXPECT_TRUE(other_messages.empty());

  // A new registration receives messages again.
  demux.RegisterHandler("CLIENT", AppendTo(&client_messages));
  message = R"({"method": "Runtime.bindingCalled", "sessionId": "CLIENT"})";
  EXPECT_EQ(CdpSessionDemux::Recipient::kCdpSessionHandler,
            demux.Route(message));
  EXPECT_EQ(1u, client_messages.size());
}

TEST(CdpSessionDemuxTest, ClearHandlersDestroysHandlersWithoutLock) {
  CdpSessionDemux demux;
  // See DestroysReplacedHandlerWithoutLock.
  bool destroyed = false;
  base::ScopedClosureRunner on_destroy(base::BindLambdaForTesting([&]() {
    demux.UnregisterHandler("OTHER");
    destroyed = true;
  }));
  demux.RegisterHandler(
      "CLIENT",
      base::BindRepeating([](const base::ScopedClosureRunner&, std::string) {},
                          std::move(on_destroy)));
  EXPECT_FALSE(destroyed);

  demux.ClearHandlers();
  EXPECT_TRUE(destroyed);
}

TEST(CdpSessionDemuxTest, SecondRegistrationReplacesHandler) {
  CdpSessionDemux demux;
  std::vector<std::string> first_messages;
  std::vector<std::string> second_messages;
  demux.RegisterHandler("CLIENT", AppendTo(&first_messages));
  demux.RegisterHandler("CLIENT", AppendTo(&second_messages));

  std::string message =
      R"({"method": "Runtime.bindingCalled", "sessionId": "CLIENT"})";
  EXPECT_EQ(CdpSessionDemux::Recipient::kCdpSessionHandler,
            demux.Route(message));
  EXPECT_TRUE(first_messages.empty());
  EXPECT_EQ(1u, second_messages.size());
}

TEST(CdpSessionDemuxTest, DestroysReplacedHandlerWithoutLock) {
  CdpSessionDemux demux;
  // The destruction of the first handler calls the demux again. That call
  // takes the lock of the demux. Thus, the test does not complete if the demux
  // destroys the replaced handler while it holds the lock.
  bool destroyed = false;
  base::ScopedClosureRunner on_destroy(base::BindLambdaForTesting([&]() {
    demux.UnregisterHandler("OTHER");
    destroyed = true;
  }));
  demux.RegisterHandler(
      "CLIENT",
      base::BindRepeating([](const base::ScopedClosureRunner&, std::string) {},
                          std::move(on_destroy)));
  EXPECT_FALSE(destroyed);

  std::vector<std::string> client_messages;
  demux.RegisterHandler("CLIENT", AppendTo(&client_messages));
  EXPECT_TRUE(destroyed);
}

TEST(CdpSessionDemuxTest, DestroysUnregisteredHandlerWithoutLock) {
  CdpSessionDemux demux;
  // See DestroysReplacedHandlerWithoutLock.
  bool destroyed = false;
  base::ScopedClosureRunner on_destroy(base::BindLambdaForTesting([&]() {
    demux.UnregisterHandler("OTHER");
    destroyed = true;
  }));
  demux.RegisterHandler(
      "CLIENT",
      base::BindRepeating([](const base::ScopedClosureRunner&, std::string) {},
                          std::move(on_destroy)));
  EXPECT_FALSE(destroyed);

  demux.UnregisterHandler("CLIENT");
  EXPECT_TRUE(destroyed);
}

TEST(ReceiveAbortHandleTest, AbortRunsClosureUntilDetach) {
  int abort_count = 0;
  scoped_refptr<ReceiveAbortHandle> handle =
      base::MakeRefCounted<ReceiveAbortHandle>(
          base::BindLambdaForTesting([&abort_count]() { ++abort_count; }));
  base::RepeatingClosure callback = handle->GetCallback();

  callback.Run();
  EXPECT_EQ(1, abort_count);

  handle->Detach();
  callback.Run();
  handle->Abort();
  EXPECT_EQ(1, abort_count);
}
