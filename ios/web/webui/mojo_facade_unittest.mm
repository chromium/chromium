// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/webui/mojo_facade.h"

#import <memory>
#import <optional>
#import <string>
#import <utility>
#import <vector>

#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/run_loop.h"
#import "base/task/single_thread_task_runner.h"
#import "base/test/ios/wait_util.h"
#import "base/test/test_future.h"
#import "base/values.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_test.h"
#import "ios/web/test/mojo_test.test-mojom.h"
#import "ios/web/web_state/web_state_impl.h"
#import "testing/gtest_mac.h"

using base::test::ios::kWaitForJSCompletionTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

namespace web {

namespace {

constexpr char16_t kExpectedFetchNextMessageScript[] =
    u"return await Mojo.internal.fetchNextMessageFromJS();";

constexpr char16_t kExpectedMessageReceivedScript[] =
    u"Mojo.internal.messageReceived(messageId, response);";

constexpr char16_t kExpectedWatchCallbackWithReadScript[] =
    u"Mojo.internal.fetchNextMessageFromNative(pipeId, readResult); "
    u"Mojo.internal.watchCallbacksHolder.callCallback(callbackId, result);";

constexpr char16_t kExpectedWatchCallbackScript[] =
    u"Mojo.internal.watchCallbacksHolder.callCallback(callbackId, result);";

class FakeWebStateWithInterfaceBinder : public FakeWebState {
 public:
  void set_has_interface_binder(bool has_interface_binder) {
    has_interface_binder_ = has_interface_binder;
  }

  InterfaceBinder* GetInterfaceBinderForMainFrame() override {
    return has_interface_binder_ ? &interface_binder_ : nullptr;
  }

 private:
  bool has_interface_binder_ = true;
  InterfaceBinder interface_binder_{this};
};

}  // namespace

// A test fixture to test MojoFacade class.
class MojoFacadeTest : public WebTest {
 protected:
  MojoFacadeTest() {
    auto web_frames_manager = std::make_unique<web::FakeWebFramesManager>();
    frames_manager_ = web_frames_manager.get();
    web_state_.SetWebFramesManager(std::move(web_frames_manager));
    facade_ = std::make_unique<MojoFacade>(&web_state_);

    auto main_frame = FakeWebFrame::Create("frameID", /*is_main_frame=*/true);

    main_frame_ = main_frame.get();
    frames_manager_->AddWebFrame(std::move(main_frame));
    main_frame_->ClearJavaScriptCallHistory();
  }

  FakeWebFrame* main_frame() { return main_frame_; }
  MojoFacade* facade() { return facade_.get(); }
  FakeWebStateWithInterfaceBinder& web_state() { return web_state_; }

  void RecreateFacade() {
    facade_.reset();
    facade_ = std::make_unique<MojoFacade>(&web_state_);
  }

  base::Value HandleMessage(const base::DictValue& message) {
    base::test::TestFuture<int, base::Value> future;
    facade()->HandleMojoMessage(0, &message, future.GetCallback());
    return std::get<1>(future.Take());
  }

  void CreateMessagePipe(uint32_t* handle0, uint32_t* handle1) {
    int handle0_id = next_handle_id_++;
    int handle1_id = next_handle_id_++;
    base::DictValue create;
    create.Set("name", "Mojo.createMessagePipe");
    base::DictValue args;
    args.Set("handle0Id", handle0_id);
    args.Set("handle1Id", handle1_id);
    create.Set("args", std::move(args));
    base::Value response = HandleMessage(create);

    // Verify handles.
    ASSERT_TRUE(response.is_dict());
    const base::DictValue& response_dict = response.GetDict();
    EXPECT_EQ(static_cast<int>(MOJO_RESULT_OK),
              response_dict.FindInt("result"));
    std::optional<int> returned_handle0 = response_dict.FindInt("handle0");
    std::optional<int> returned_handle1 = response_dict.FindInt("handle1");
    ASSERT_TRUE(returned_handle0.has_value());
    ASSERT_TRUE(returned_handle1.has_value());
    *handle0 = static_cast<uint32_t>(*returned_handle0);
    *handle1 = static_cast<uint32_t>(*returned_handle1);
  }

  void CloseHandle(uint32_t handle) {
    base::DictValue close;
    close.Set("name", "MojoHandle.close");
    base::DictValue args;
    args.Set("handle", static_cast<int>(handle));
    close.Set("args", std::move(args));
    base::Value result = HandleMessage(close);
    EXPECT_TRUE(result.is_none());
  }

  int WatchHandle(uint32_t handle, int callback_id) {
    base::DictValue watch;
    watch.Set("name", "MojoHandle.watch");
    base::DictValue args;
    args.Set("handle", static_cast<int>(handle));
    args.Set("signals", static_cast<int>(MOJO_HANDLE_SIGNAL_READABLE));
    args.Set("callbackId", callback_id);
    watch.Set("args", std::move(args));
    base::Value result = HandleMessage(watch);
    EXPECT_TRUE(result.is_int());
    return result.is_int() ? result.GetInt() : 0;
  }

  void CancelWatch(uint32_t handle, int watch_id) {
    base::DictValue cancel_watch;
    cancel_watch.Set("name", "MojoWatcher.cancel");
    base::DictValue args;
    args.Set("watchId", watch_id);
    cancel_watch.Set("args", std::move(args));
    EXPECT_TRUE(HandleMessage(cancel_watch).is_none());
  }

  void WriteMessage(uint32_t handle, std::string_view buffer) {
    base::DictValue write;
    write.Set("name", "MojoHandle.writeMessage");
    base::DictValue args;
    args.Set("handle", static_cast<int>(handle));
    args.Set("handles", base::ListValue());
    args.Set("buffer", buffer);
    write.Set("args", std::move(args));
    base::Value result = HandleMessage(write);
    ASSERT_TRUE(result.is_int());
    EXPECT_EQ(static_cast<int>(MOJO_RESULT_OK), result.GetInt());
  }

  struct JavaScriptCall {
    std::u16string script;
    base::DictValue parameters;
  };

  JavaScriptCall WaitForLastJavaScriptCall() {
    EXPECT_TRUE(WaitUntilConditionOrTimeout(
        kWaitForJSCompletionTimeout, /*run_message_loop=*/true, ^bool {
          return !main_frame()->GetLastJavaScriptCall().empty();
        }));

    JavaScriptCall call;
    call.script = main_frame()->GetLastJavaScriptCall();
    const std::vector<base::DictValue>& params_history =
        main_frame()->GetAsyncJavaScriptParametersHistory();
    if (!params_history.empty()) {
      call.parameters = params_history.back().Clone();
    }
    main_frame()->ClearJavaScriptCallHistory();
    return call;
  }

  // Issues a single `AwaitNextMessage()` poll returning `envelope` and drains
  // one turn of the task queue so `OnAwaitNextMessageCompleted()` runs without
  // spinning on re-armed polls.
  void PollOnceWithResult(base::Value* envelope) {
    main_frame()->AddResultForExecutedJs(envelope,
                                         kExpectedFetchNextMessageScript);
    main_frame()->ClearJavaScriptCallHistory();

    facade()->AwaitNextMessage();
    main_frame()->AddResultForExecutedJs(nullptr,
                                         kExpectedFetchNextMessageScript);

    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  void ExpectWatchCallbackWithABCD(const JavaScriptCall& call,
                                   uint32_t handle,
                                   int callback_id) {
    EXPECT_EQ(kExpectedWatchCallbackWithReadScript, call.script);
    EXPECT_EQ(4u, call.parameters.size());
    EXPECT_EQ(static_cast<int>(handle), call.parameters.FindInt("pipeId"));
    EXPECT_EQ(callback_id, call.parameters.FindInt("callbackId"));
    EXPECT_EQ(static_cast<int>(MOJO_RESULT_OK),
              call.parameters.FindInt("result"));
    const base::DictValue* read_result = call.parameters.FindDict("readResult");
    ASSERT_NE(nullptr, read_result);
    EXPECT_EQ(3u, read_result->size());
    EXPECT_EQ(static_cast<int>(MOJO_RESULT_OK), read_result->FindInt("result"));
    const base::ListValue* handles = read_result->FindList("handles");
    ASSERT_NE(nullptr, handles);
    EXPECT_TRUE(handles->empty());
    const base::ListValue* buffer = read_result->FindList("buffer");
    ASSERT_NE(nullptr, buffer);
    base::ListValue expected_buffer;
    expected_buffer.Append(65);
    expected_buffer.Append(66);
    expected_buffer.Append(67);
    expected_buffer.Append(68);
    EXPECT_EQ(expected_buffer, *buffer);
  }

 private:
  int next_handle_id_ = 1;
  FakeWebStateWithInterfaceBinder web_state_;
  raw_ptr<web::FakeWebFramesManager> frames_manager_;
  raw_ptr<FakeWebFrame> main_frame_;
  std::unique_ptr<MojoFacade> facade_;
};

// Tests binding an interface.
TEST_F(MojoFacadeTest, BindInterface) {
  uint32_t handle0 = 0;
  uint32_t handle1 = 0;
  CreateMessagePipe(&handle0, &handle1);

  // Pass handle0 as interface request.
  base::DictValue connect;
  connect.Set("name", "Mojo.bindInterface");
  base::DictValue args;
  args.Set("interfaceName", ".TestUIHandlerMojo");
  args.Set("requestHandle", static_cast<int>(handle0));
  connect.Set("args", std::move(args));

  base::Value result = HandleMessage(connect);
  ASSERT_TRUE(result.is_int());
  EXPECT_EQ(static_cast<int>(MOJO_RESULT_OK), result.GetInt());

  CloseHandle(handle1);
}

// Tests watching the pipe.
TEST_F(MojoFacadeTest, Watch) {
  uint32_t handle0, handle1;
  CreateMessagePipe(&handle0, &handle1);

  // Start watching one end of the pipe.
  const int kCallbackId = 99;
  WatchHandle(handle0, kCallbackId);

  // Write to the other end of the pipe.
  WriteMessage(handle1, "QUJDRA==");  // "ABCD" in base-64

  ExpectWatchCallbackWithABCD(WaitForLastJavaScriptCall(), handle0,
                              kCallbackId);

  CloseHandle(handle0);
  CloseHandle(handle1);
}

// Tests that a watcher is automatically re-armed after its callback runs.
TEST_F(MojoFacadeTest, WatcherRearming) {
  uint32_t handle0, handle1;
  CreateMessagePipe(&handle0, &handle1);

  // Start watching one end of the pipe.
  const int kCallbackId = 99;
  WatchHandle(handle0, kCallbackId);

  // Write to the other end of the pipe.
  WriteMessage(handle1, "QUJDRA==");  // "ABCD" in base-64

  ExpectWatchCallbackWithABCD(WaitForLastJavaScriptCall(), handle0,
                              kCallbackId);

  // Write to the other end of the pipe.
  WriteMessage(handle1, "QUJDRA==");  // "ABCD" in base-64

  // Check the watcher was rearmed and works.
  ExpectWatchCallbackWithABCD(WaitForLastJavaScriptCall(), handle0,
                              kCallbackId);

  CloseHandle(handle0);
  CloseHandle(handle1);
}

// Tests canceling a handle watcher stops future notifications.
TEST_F(MojoFacadeTest, CancelWatch) {
  uint32_t handle0, handle1;
  CreateMessagePipe(&handle0, &handle1);

  // Make 2 watchers on one end of the pipe.
  const int kCallbackId1 = 99;
  const int kCallbackId2 = 101;
  WatchHandle(handle0, kCallbackId1);
  const int watch_id2 = WatchHandle(handle0, kCallbackId2);

  // Write to the other end of the pipe.
  WriteMessage(handle1, "QUJDRA==");  // "ABCD" in base-64

  // Watcher 1 also ran, but `GetLastJavaScriptCall()` stores only the last one.
  JavaScriptCall call2 = WaitForLastJavaScriptCall();
  EXPECT_EQ(kExpectedWatchCallbackWithReadScript, call2.script);
  EXPECT_EQ(static_cast<int>(handle0), call2.parameters.FindInt("pipeId"));
  EXPECT_EQ(kCallbackId2, call2.parameters.FindInt("callbackId"));
  EXPECT_EQ(static_cast<int>(MOJO_RESULT_OK),
            call2.parameters.FindInt("result"));
  const base::DictValue* read_result2 = call2.parameters.FindDict("readResult");
  ASSERT_NE(nullptr, read_result2);
  EXPECT_EQ(static_cast<int>(MOJO_RESULT_SHOULD_WAIT),
            read_result2->FindInt("result"));

  // Cancel the second watcher and write again.
  CancelWatch(handle0, watch_id2);
  WriteMessage(handle1, "QUJDRA==");  // "ABCD" in base-64

  // Only the first watcher should be notified.
  ExpectWatchCallbackWithABCD(WaitForLastJavaScriptCall(), handle0,
                              kCallbackId1);

  CloseHandle(handle0);
  CloseHandle(handle1);
}

// Tests reading and writing messages on a pipe via watchers.
TEST_F(MojoFacadeTest, ReadWrite) {
  uint32_t handle0, handle1;
  CreateMessagePipe(&handle0, &handle1);

  const int kCallbackId = 123;
  WatchHandle(handle0, kCallbackId);

  // Write to the other end of the pipe.
  WriteMessage(handle1, "QUJDRA==");  // "ABCD" in base-64

  ExpectWatchCallbackWithABCD(WaitForLastJavaScriptCall(), handle0,
                              kCallbackId);

  CloseHandle(handle0);
  CloseHandle(handle1);
}

// Tests that HasRegisteredInterfaces() correctly reflects registered
// interfaces.
TEST_F(MojoFacadeTest, HasRegisteredInterfaces) {
  WebState::InterfaceBinder* binder =
      web_state().GetInterfaceBinderForMainFrame();
  EXPECT_FALSE(binder->HasRegisteredInterfaces());

  binder->AddInterface("FakeInterface",
                       /*callback=*/base::DoNothing());
  EXPECT_TRUE(binder->HasRegisteredInterfaces());

  binder->RemoveInterface("FakeInterface");
  EXPECT_FALSE(binder->HasRegisteredInterfaces());
}

// Tests that a page load failure does not start message polling.
TEST_F(MojoFacadeTest, PageLoadedFailureDoesNotStartPolling) {
  main_frame()->ClearJavaScriptCallHistory();
  web_state().OnPageLoaded(PageLoadCompletionStatus::FAILURE);
  EXPECT_TRUE(main_frame()->GetLastJavaScriptCall().empty());
}

// Tests that receiving an invalid message during polling is handled safely.
TEST_F(MojoFacadeTest, AwaitNextMessageWithInvalidMessage) {
  base::Value invalid_msg(base::Value::Type::DICT);
  main_frame()->AddResultForExecutedJs(&invalid_msg,
                                       kExpectedFetchNextMessageScript);

  main_frame()->ClearJavaScriptCallHistory();
  facade()->AwaitNextMessage();

  EXPECT_EQ(kExpectedFetchNextMessageScript,
            WaitForLastJavaScriptCall().script);

  main_frame()->AddResultForExecutedJs(nullptr,
                                       kExpectedFetchNextMessageScript);
}

// Tests that calling AwaitNextMessage while a poll is active does not trigger
// duplicate JavaScript calls.
TEST_F(MojoFacadeTest, AwaitNextMessagePreventsConcurrentPolls) {
  main_frame()->ClearJavaScriptCallHistory();

  facade()->AwaitNextMessage();
  EXPECT_EQ(1u, main_frame()->GetJavaScriptCallHistory().size());

  facade()->AwaitNextMessage();
  EXPECT_EQ(1u, main_frame()->GetJavaScriptCallHistory().size());
}

// Tests that writing to an invalid pipe handle is safely handled.
TEST_F(MojoFacadeTest, WriteMessageWithInvalidPipe) {
  base::DictValue write;
  write.Set("name", "MojoHandle.writeMessage");
  base::DictValue args;
  args.Set("handle", 999999);
  args.Set("handles", base::ListValue());
  args.Set("buffer", "test");
  write.Set("args", std::move(args));

  base::Value result = HandleMessage(write);
  ASSERT_TRUE(result.is_int());
  EXPECT_EQ(static_cast<int>(MOJO_RESULT_INVALID_ARGUMENT), result.GetInt());
}

// Tests that binding an interface with an invalid requestHandle argument is
// safely handled and returns MOJO_RESULT_INVALID_ARGUMENT.
TEST_F(MojoFacadeTest, BindInterfaceWithInvalidHandle) {
  base::DictValue bind;
  bind.Set("name", "Mojo.bindInterface");
  base::DictValue args;
  args.Set("interfaceName", "FakeInterface");
  args.Set("requestHandle", 999999);
  bind.Set("args", std::move(args));

  base::Value result = HandleMessage(bind);
  ASSERT_TRUE(result.is_int());
  EXPECT_EQ(static_cast<int>(MOJO_RESULT_INVALID_ARGUMENT), result.GetInt());
}

// Tests that a same-document navigation (such as a location hash change)
// preserves existing Mojo pipes.
TEST_F(MojoFacadeTest, SameDocumentNavigationPreservesPipesAndWatchers) {
  WebState::InterfaceBinder* binder =
      web_state().GetInterfaceBinderForMainFrame();
  binder->AddInterface("FakeInterface", /*callback=*/base::DoNothing());

  uint32_t handle0, handle1;
  CreateMessagePipe(&handle0, &handle1);
  const int kCallbackId = 99;
  WatchHandle(handle0, kCallbackId);

  // Simulate a same-document navigation (e.g. changing window.location.hash),
  // which triggers DidFinishNavigation followed by PageLoaded.
  FakeNavigationContext context;
  context.SetHasCommitted(true);
  context.SetIsSameDocument(true);
  web_state().OnNavigationFinished(&context);
  web_state().OnPageLoaded(PageLoadCompletionStatus::SUCCESS);
  EXPECT_EQ(kExpectedFetchNextMessageScript,
            WaitForLastJavaScriptCall().script);

  // Existing pipes must remain active and accept messages.
  WriteMessage(handle1, "QUJDRA==");  // "ABCD" in base-64

  CloseHandle(handle0);
  CloseHandle(handle1);
}

// Tests that `MojoFacade` handles a `nullptr` `InterfaceBinder` safely in
// `PageLoaded()` and `HandleMojoBindInterface()`.
TEST_F(MojoFacadeTest, NullInterfaceBinderHandledSafely) {
  web_state().set_has_interface_binder(false);
  RecreateFacade();
  EXPECT_TRUE(main_frame()->GetLastJavaScriptCall().empty());

  // `PageLoaded()` must not crash or poll when binder is `nullptr`.
  web_state().OnPageLoaded(PageLoadCompletionStatus::SUCCESS);
  EXPECT_TRUE(main_frame()->GetLastJavaScriptCall().empty());

  // Create a message pipe and attempt `Mojo.bindInterface` with a `nullptr`
  // binder.
  uint32_t handle0 = 0;
  uint32_t handle1 = 0;
  CreateMessagePipe(&handle0, &handle1);

  base::DictValue bind;
  bind.Set("name", "Mojo.bindInterface");
  base::DictValue bind_args;
  bind_args.Set("interfaceName", "FakeInterface");
  bind_args.Set("requestHandle", static_cast<int>(handle0));
  bind.Set("args", std::move(bind_args));

  base::Value result = HandleMessage(bind);
  ASSERT_TRUE(result.is_int());
  EXPECT_EQ(static_cast<int>(MOJO_RESULT_FAILED_PRECONDITION), result.GetInt());

  CloseHandle(handle1);
}

// Tests that closing a watched pipe's peer invokes the watch callback without
// reading from the pipe or passing `pipeId` / `readResult`.
TEST_F(MojoFacadeTest, WatcherPeerClosedInvokesCallbackWithoutReadResult) {
  uint32_t handle0 = 0;
  uint32_t handle1 = 0;
  CreateMessagePipe(&handle0, &handle1);

  const int kCallbackId = 77;
  WatchHandle(handle0, kCallbackId);

  // Closing the peer makes `MOJO_HANDLE_SIGNAL_READABLE` unsatisfiable,
  // triggering `OnWatcherCallback()` with `MOJO_RESULT_FAILED_PRECONDITION`.
  CloseHandle(handle1);

  JavaScriptCall call = WaitForLastJavaScriptCall();
  EXPECT_EQ(kExpectedWatchCallbackScript, call.script);
  EXPECT_EQ(2u, call.parameters.size());
  EXPECT_EQ(kCallbackId, call.parameters.FindInt("callbackId"));
  EXPECT_EQ(static_cast<int>(MOJO_RESULT_FAILED_PRECONDITION),
            call.parameters.FindInt("result"));

  CloseHandle(handle0);
}

// Tests that message replies use a constant JS template with structured
// parameters so arbitrary payloads cannot inject JavaScript.
TEST_F(MojoFacadeTest, MessageReplyUsesConstantTemplateAndStructuredParams) {
  base::DictValue message;
  message.Set("name", "evil\"); alert(1); //");
  message.Set("args", base::DictValue());

  base::DictValue envelope;
  envelope.Set("message_id", 7);
  envelope.Set("message", std::move(message));
  base::Value result_value(std::move(envelope));

  PollOnceWithResult(&result_value);

  const std::vector<std::u16string>& history =
      main_frame()->GetJavaScriptCallHistory();
  ASSERT_EQ(3u, history.size());
  EXPECT_EQ(kExpectedFetchNextMessageScript, history[0]);
  EXPECT_EQ(kExpectedMessageReceivedScript, history[1]);
  EXPECT_EQ(kExpectedFetchNextMessageScript, history[2]);

  const std::vector<base::DictValue>& params_history =
      main_frame()->GetAsyncJavaScriptParametersHistory();
  ASSERT_EQ(3u, params_history.size());
  EXPECT_TRUE(params_history[0].empty());
  EXPECT_EQ(2u, params_history[1].size());
  EXPECT_EQ(7, params_history[1].FindInt("messageId"));
  const base::Value* response = params_history[1].Find("response");
  ASSERT_NE(nullptr, response);
  EXPECT_TRUE(response->is_none());
  EXPECT_TRUE(params_history[2].empty());
}

// Tests that `OnAwaitNextMessageCompleted()` passes structured non-`NONE`
// response dictionaries via `ExecuteAsyncJavaScript()` parameters.
TEST_F(MojoFacadeTest, MessageReplyPassesStructuredResponseParameters) {
  base::DictValue args;
  args.Set("handle0Id", 10);
  args.Set("handle1Id", 11);

  base::DictValue message;
  message.Set("name", "Mojo.createMessagePipe");
  message.Set("args", std::move(args));

  base::DictValue envelope;
  envelope.Set("message_id", 42);
  envelope.Set("message", std::move(message));
  base::Value result_value(std::move(envelope));

  PollOnceWithResult(&result_value);

  const std::vector<std::u16string>& history =
      main_frame()->GetJavaScriptCallHistory();
  ASSERT_EQ(3u, history.size());
  EXPECT_EQ(kExpectedFetchNextMessageScript, history[0]);
  EXPECT_EQ(kExpectedMessageReceivedScript, history[1]);
  EXPECT_EQ(kExpectedFetchNextMessageScript, history[2]);

  const std::vector<base::DictValue>& params_history =
      main_frame()->GetAsyncJavaScriptParametersHistory();
  ASSERT_EQ(3u, params_history.size());
  EXPECT_TRUE(params_history[0].empty());
  EXPECT_EQ(2u, params_history[1].size());
  EXPECT_EQ(42, params_history[1].FindInt("messageId"));
  const base::DictValue* response = params_history[1].FindDict("response");
  ASSERT_NE(nullptr, response);
  EXPECT_EQ(3u, response->size());
  EXPECT_EQ(static_cast<int>(MOJO_RESULT_OK), response->FindInt("result"));
  EXPECT_EQ(10, response->FindInt("handle0"));
  EXPECT_EQ(11, response->FindInt("handle1"));
  EXPECT_TRUE(params_history[2].empty());

  CloseHandle(10);
  CloseHandle(11);
}

}  // namespace web
