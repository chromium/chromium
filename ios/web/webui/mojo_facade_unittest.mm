// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/webui/mojo_facade.h"

#import <memory>
#import <optional>
#import <string>
#import <string_view>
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
#import "ios/web/test/test_url_constants.h"
#import "ios/web/web_state/web_state_impl.h"
#import "testing/gtest_mac.h"
#import "url/gurl.h"
#import "url/origin.h"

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

constexpr char kFakeInterfaceName[] = "FakeInterface";

// "ABCD" in base-64.
constexpr char kBase64ABCD[] = "QUJDRA==";

GURL TestWebUIURL(std::string_view host = "testwebui") {
  return GURL(std::string(kTestWebUIScheme) + "://" + std::string(host) + "/");
}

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
 public:
  // Removes the current main frame and adds a replacement main frame with
  // `frame_id` and `origin`, updating `main_frame_`. Bound as an interface
  // binder callback to simulate re-entrant frame replacement.
  void ReplaceMainFrameOnBind(const std::string& frame_id,
                              url::Origin origin,
                              mojo::GenericPendingReceiver* /*receiver*/) {
    RemoveMainFrame();
    auto replacement = FakeWebFrame::Create(frame_id, /*is_main_frame=*/true,
                                            std::move(origin));
    main_frame_ = replacement.get();
    frames_manager_->AddWebFrame(std::move(replacement));
  }

 protected:
  MojoFacadeTest() {
    const GURL webui_url = TestWebUIURL();
    allowed_origin_ = url::Origin::Create(webui_url);

    auto web_frames_manager = std::make_unique<web::FakeWebFramesManager>();
    frames_manager_ = web_frames_manager.get();
    web_state_.SetWebFramesManager(std::move(web_frames_manager));
    facade_ = std::make_unique<MojoFacade>(&web_state_, allowed_origin_);

    auto main_frame =
        FakeWebFrame::Create("frameID", /*is_main_frame=*/true, webui_url);

    main_frame_ = main_frame.get();
    frames_manager_->AddWebFrame(std::move(main_frame));
    main_frame_->ClearJavaScriptCallHistory();
  }

  FakeWebFrame* main_frame() { return main_frame_; }
  FakeWebFramesManager* frames_manager() { return frames_manager_; }
  MojoFacade* facade() { return facade_.get(); }
  FakeWebStateWithInterfaceBinder& web_state() { return web_state_; }
  const url::Origin& allowed_origin() const { return allowed_origin_; }

  void RecreateFacade() {
    facade_.reset();
    facade_ = std::make_unique<MojoFacade>(&web_state_, allowed_origin_);
  }

  FakeWebFrame* AddUntrustedMainFrame() {
    auto frame =
        FakeWebFrame::Create("evilFrame", /*is_main_frame=*/true,
                             url::Origin::Create(GURL("https://evil.com/")));
    FakeWebFrame* frame_ptr = frame.get();
    frames_manager_->AddWebFrame(std::move(frame));
    return frame_ptr;
  }

  void RemoveMainFrame() {
    if (!main_frame_) {
      return;
    }
    std::string frame_id = main_frame_->GetFrameId();
    main_frame_ = nullptr;
    frames_manager_->RemoveWebFrame(frame_id);
  }

  // Invokes `HandleMojoMessage()` on `target` and returns the response
  // `base::Value` passed to `completion`, or `std::nullopt` if
  // `HandleMojoMessage()` returns early without handling `message`.
  std::optional<base::Value> TryHandleMessage(MojoFacade* target,
                                              const base::DictValue& message,
                                              int message_id = 0) {
    std::optional<base::Value> result;
    target->HandleMojoMessage(
        message_id, &message,
        base::BindOnce([](std::optional<base::Value>* out, int /*message_id*/,
                          base::Value value) { *out = std::move(value); },
                       &result));
    return result;
  }

  base::Value HandleMessage(const base::DictValue& message) {
    base::test::TestFuture<int, base::Value> future;
    facade()->HandleMojoMessage(0, &message, future.GetCallback());
    return std::get<1>(future.Take());
  }

  struct StandaloneFacade {
    StandaloneFacade() {
      auto manager = std::make_unique<web::FakeWebFramesManager>();
      frames_manager = manager.get();
      web_state.SetWebFramesManager(std::move(manager));
    }

    StandaloneFacade(const StandaloneFacade&) = delete;
    StandaloneFacade& operator=(const StandaloneFacade&) = delete;
    ~StandaloneFacade() = default;

    FakeWebFrame* AddFrame(const std::string& frame_id,
                           bool is_main_frame,
                           url::Origin origin) {
      auto frame =
          FakeWebFrame::Create(frame_id, is_main_frame, std::move(origin));
      FakeWebFrame* frame_ptr = frame.get();
      frames_manager->AddWebFrame(std::move(frame));
      return frame_ptr;
    }

    void InitFacade(url::Origin origin) {
      facade.emplace(&web_state, std::move(origin));
    }

    FakeWebStateWithInterfaceBinder web_state;
    raw_ptr<web::FakeWebFramesManager> frames_manager = nullptr;
    std::optional<MojoFacade> facade;
  };

  base::DictValue BuildBindInterfaceMessage(std::string_view interface_name,
                                            int request_handle) {
    base::DictValue args;
    args.Set("interfaceName", interface_name);
    args.Set("requestHandle", request_handle);
    base::DictValue message;
    message.Set("name", "Mojo.bindInterface");
    message.Set("args", std::move(args));
    return message;
  }

  base::DictValue BuildCreateMessagePipeMessage(int handle0_id,
                                                int handle1_id) {
    base::DictValue args;
    args.Set("handle0Id", handle0_id);
    args.Set("handle1Id", handle1_id);
    base::DictValue message;
    message.Set("name", "Mojo.createMessagePipe");
    message.Set("args", std::move(args));
    return message;
  }

  base::DictValue BuildWriteMessage(int handle, std::string_view buffer) {
    base::DictValue args;
    args.Set("handle", handle);
    args.Set("handles", base::ListValue());
    args.Set("buffer", buffer);
    base::DictValue message;
    message.Set("name", "MojoHandle.writeMessage");
    message.Set("args", std::move(args));
    return message;
  }

  base::DictValue BuildWatchMessage(int handle, int callback_id) {
    base::DictValue args;
    args.Set("handle", handle);
    args.Set("signals", static_cast<int>(MOJO_HANDLE_SIGNAL_READABLE));
    args.Set("callbackId", callback_id);
    base::DictValue message;
    message.Set("name", "MojoHandle.watch");
    message.Set("args", std::move(args));
    return message;
  }

  base::Value BuildMessageEnvelope(int message_id, base::DictValue message) {
    base::DictValue envelope;
    envelope.Set("message_id", message_id);
    envelope.Set("message", std::move(message));
    return base::Value(std::move(envelope));
  }

  void FlushCurrentTaskRunner() {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  void CreateMessagePipe(uint32_t* handle0, uint32_t* handle1) {
    int handle0_id = next_handle_id_++;
    int handle1_id = next_handle_id_++;
    base::Value response =
        HandleMessage(BuildCreateMessagePipeMessage(handle0_id, handle1_id));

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
    base::Value result =
        HandleMessage(BuildWatchMessage(static_cast<int>(handle), callback_id));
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
    base::Value result =
        HandleMessage(BuildWriteMessage(static_cast<int>(handle), buffer));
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
  void PollOnceWithResult(base::Value envelope) {
    PollOnceWithResult(facade(), main_frame(), std::move(envelope));
  }

  void PollOnceWithResult(MojoFacade* target_facade,
                          FakeWebFrame* target_frame,
                          base::Value envelope) {
    target_frame->AddResultForExecutedJs(&envelope,
                                         kExpectedFetchNextMessageScript);
    target_frame->ClearJavaScriptCallHistory();

    target_facade->AwaitNextMessage();
    target_frame->AddResultForExecutedJs(nullptr,
                                         kExpectedFetchNextMessageScript);

    FlushCurrentTaskRunner();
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
  url::Origin allowed_origin_;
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
  WriteMessage(handle1, kBase64ABCD);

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
  WriteMessage(handle1, kBase64ABCD);

  ExpectWatchCallbackWithABCD(WaitForLastJavaScriptCall(), handle0,
                              kCallbackId);

  // Write to the other end of the pipe.
  WriteMessage(handle1, kBase64ABCD);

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
  WriteMessage(handle1, kBase64ABCD);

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
  WriteMessage(handle1, kBase64ABCD);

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
  WriteMessage(handle1, kBase64ABCD);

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

  binder->AddInterface(kFakeInterfaceName,
                       /*callback=*/base::DoNothing());
  EXPECT_TRUE(binder->HasRegisteredInterfaces());

  binder->RemoveInterface(kFakeInterfaceName);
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
  args.Set("interfaceName", kFakeInterfaceName);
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
  binder->AddInterface(kFakeInterfaceName, /*callback=*/base::DoNothing());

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
  WriteMessage(handle1, kBase64ABCD);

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
  bind_args.Set("interfaceName", kFakeInterfaceName);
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

  PollOnceWithResult(BuildMessageEnvelope(7, std::move(message)));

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
  PollOnceWithResult(
      BuildMessageEnvelope(42, BuildCreateMessagePipeMessage(10, 11)));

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

// Tests that MojoFacade refuses to poll or bind on untrusted origins (non-WebUI
// HTTPS origin, opaque origin, `file:` origin, wrong WebUI host, and wrong
// scheme).
TEST_F(MojoFacadeTest, RejectsUntrustedOrigins) {
  const std::vector<url::Origin> untrusted_origins = {
      url::Origin::Create(GURL("https://evil.com/")),
      url::Origin(),
      url::Origin::Create(GURL("file:///tmp/page.html")),
      url::Origin::Create(TestWebUIURL("otherhost")),
      url::Origin::Create(
          GURL(std::string(kTestAppSpecificScheme) + "://testwebui/")),
  };

  for (const url::Origin& origin : untrusted_origins) {
    StandaloneFacade env;
    env.web_state.GetInterfaceBinderForMainFrame()->AddInterface(
        kFakeInterfaceName, base::DoNothing());
    FakeWebFrame* frame =
        env.AddFrame("untrustedFrame", /*is_main_frame=*/true, origin);
    env.InitFacade(allowed_origin());
    EXPECT_TRUE(frame->GetLastJavaScriptCall().empty());

    env.facade->AwaitNextMessage();
    EXPECT_TRUE(frame->GetLastJavaScriptCall().empty());

    env.web_state.OnPageLoaded(PageLoadCompletionStatus::SUCCESS);
    EXPECT_TRUE(frame->GetLastJavaScriptCall().empty());

    EXPECT_FALSE(TryHandleMessage(&*env.facade, BuildBindInterfaceMessage(
                                                    kFakeInterfaceName, 1))
                     .has_value());
  }
}

// Tests that MojoFacade ignores subframes even when their origin matches
// `allowed_origin`.
TEST_F(MojoFacadeTest, IgnoresSubframeWithAllowedOrigin) {
  StandaloneFacade env;
  env.web_state.GetInterfaceBinderForMainFrame()->AddInterface(
      kFakeInterfaceName, base::DoNothing());
  env.InitFacade(allowed_origin());

  FakeWebFrame* subframe =
      env.AddFrame("subframe", /*is_main_frame=*/false, allowed_origin());

  env.facade->AwaitNextMessage();
  env.web_state.OnPageLoaded(PageLoadCompletionStatus::SUCCESS);
  EXPECT_TRUE(subframe->GetLastJavaScriptCall().empty());

  EXPECT_FALSE(TryHandleMessage(&*env.facade, BuildBindInterfaceMessage(
                                                  kFakeInterfaceName, 1))
                   .has_value());
}

// Tests that MojoFacade ignores polling, pipe creation, writes, watches, and
// interface binds when no allowed main frame is attached.
TEST_F(MojoFacadeTest, DeniesOperationsWithoutAllowedMainFrame) {
  web_state().GetInterfaceBinderForMainFrame()->AddInterface(kFakeInterfaceName,
                                                             base::DoNothing());
  uint32_t handle0 = 0;
  uint32_t handle1 = 0;
  CreateMessagePipe(&handle0, &handle1);

  RemoveMainFrame();

  facade()->AwaitNextMessage();
  web_state().OnPageLoaded(PageLoadCompletionStatus::SUCCESS);

  EXPECT_FALSE(TryHandleMessage(
                   facade(), BuildBindInterfaceMessage(
                                 kFakeInterfaceName, static_cast<int>(handle0)))
                   .has_value());
  EXPECT_FALSE(
      TryHandleMessage(facade(), BuildCreateMessagePipeMessage(100, 101))
          .has_value());
  EXPECT_FALSE(
      TryHandleMessage(
          facade(), BuildWriteMessage(static_cast<int>(handle1), kBase64ABCD))
          .has_value());
  EXPECT_FALSE(TryHandleMessage(
                   facade(), BuildWatchMessage(static_cast<int>(handle0), 55))
                   .has_value());
}

// Tests that an untrusted main frame arriving between AwaitNextMessage() and
// its completion neither sends messageReceived nor re-arms polling.
TEST_F(MojoFacadeTest, MidFlightUntrustedMainFrameStopsPollingAndDropsReply) {
  base::Value result_value =
      BuildMessageEnvelope(42, BuildCreateMessagePipeMessage(10, 11));

  main_frame()->AddResultForExecutedJs(&result_value,
                                       kExpectedFetchNextMessageScript);
  main_frame()->ClearJavaScriptCallHistory();

  // Start polling while allowed main frame is attached, then replace with an
  // untrusted main frame before the posted async callback runs.
  facade()->AwaitNextMessage();
  main_frame()->AddResultForExecutedJs(nullptr,
                                       kExpectedFetchNextMessageScript);
  ASSERT_EQ(1u, main_frame()->GetJavaScriptCallHistory().size());

  FakeWebFrame* evil_frame = AddUntrustedMainFrame();

  // Flush the posted `ExecuteAsyncJavaScript` completion task on the UI thread.
  FlushCurrentTaskRunner();

  // Only the original poll call should exist; neither messageReceived nor a
  // second fetchNextMessageFromJS call should have been issued.
  EXPECT_EQ(1u, main_frame()->GetJavaScriptCallHistory().size());
  EXPECT_EQ(kExpectedFetchNextMessageScript,
            main_frame()->GetLastJavaScriptCall());
  EXPECT_TRUE(evil_frame->GetLastJavaScriptCall().empty());
}

// Tests that an untrusted main frame becoming available resets existing frame
// state, pipes, and watchers.
TEST_F(MojoFacadeTest, UntrustedMainFrameResetsState) {
  uint32_t handle0 = 0;
  uint32_t handle1 = 0;
  CreateMessagePipe(&handle0, &handle1);
  WatchHandle(handle0, /*callback_id=*/42);

  // Replace main frame with an untrusted origin.
  FakeWebFrame* evil_frame = AddUntrustedMainFrame();

  // Existing handles/watchers were cleared and binding is ignored.
  EXPECT_FALSE(TryHandleMessage(
                   facade(), BuildBindInterfaceMessage(
                                 kFakeInterfaceName, static_cast<int>(handle0)))
                   .has_value());
  EXPECT_TRUE(evil_frame->GetLastJavaScriptCall().empty());
}

// Tests that `MojoFacade` is decoupled from WebUI schemes and permits a
// non-WebUI origin when the main frame matches `allowed_origin`, while denying
// mismatches.
TEST_F(MojoFacadeTest, AllowsNonWebUICapabilityOrigin) {
  const GURL capability_url("https://capability.example/app");
  const url::Origin capability_origin = url::Origin::Create(capability_url);

  StandaloneFacade env;
  bool bound = false;
  env.web_state.GetInterfaceBinderForMainFrame()->AddInterface(
      "CapabilityInterface",
      base::BindRepeating(
          [](bool* bound_flag, mojo::GenericPendingReceiver* receiver) {
            *bound_flag = true;
          },
          &bound));
  FakeWebFrame* frame = env.AddFrame("capabilityFrame", /*is_main_frame=*/true,
                                     capability_origin);
  env.InitFacade(capability_origin);

  env.web_state.OnPageLoaded(PageLoadCompletionStatus::SUCCESS);
  EXPECT_EQ(kExpectedFetchNextMessageScript, frame->GetLastJavaScriptCall());

  std::optional<base::Value> create_result =
      TryHandleMessage(&*env.facade, BuildCreateMessagePipeMessage(1, 2), 0);
  ASSERT_TRUE(create_result.has_value() && create_result->is_dict());

  std::optional<base::Value> bind_result = TryHandleMessage(
      &*env.facade, BuildBindInterfaceMessage("CapabilityInterface", 1), 1);
  ASSERT_TRUE(bind_result.has_value() && bind_result->is_int());
  EXPECT_EQ(static_cast<int>(MOJO_RESULT_OK), bind_result->GetInt());
  EXPECT_TRUE(bound);

  // Replacing the main frame with a different origin must ignore subsequent
  // binds.
  env.frames_manager->RemoveWebFrame("capabilityFrame");
  env.AddFrame("otherFrame", /*is_main_frame=*/true,
               url::Origin::Create(GURL("https://other.example/")));
  EXPECT_FALSE(
      TryHandleMessage(&*env.facade,
                       BuildBindInterfaceMessage("CapabilityInterface", 2), 2)
          .has_value());
}

// Tests that an untrusted main frame arriving before a queued watcher fires
// cancels the watcher and dispatches no JavaScript.
TEST_F(MojoFacadeTest, UntrustedMainFrameCancelsPendingWatcher) {
  uint32_t handle0 = 0;
  uint32_t handle1 = 0;
  CreateMessagePipe(&handle0, &handle1);
  WatchHandle(handle0, /*callback_id=*/42);

  // Write to the peer so the watcher task is queued, then replace the main
  // frame with an untrusted origin before the task executes.
  WriteMessage(handle1, kBase64ABCD);
  main_frame()->ClearJavaScriptCallHistory();
  FakeWebFrame* evil_frame = AddUntrustedMainFrame();

  FlushCurrentTaskRunner();

  EXPECT_TRUE(main_frame()->GetLastJavaScriptCall().empty());
  EXPECT_TRUE(evil_frame->GetLastJavaScriptCall().empty());
}

// Tests that replacing an existing allowed main frame via
// `WebFrameBecameAvailable()` resets stale pipes, watchers, and polling state.
TEST_F(MojoFacadeTest, ReplacingAllowedMainFrameResetsState) {
  uint32_t handle0 = 0;
  uint32_t handle1 = 0;
  CreateMessagePipe(&handle0, &handle1);
  facade()->AwaitNextMessage();

  auto replacement_frame = FakeWebFrame::Create(
      "replacementFrame", /*is_main_frame=*/true, allowed_origin());
  FakeWebFrame* replacement_frame_ptr = replacement_frame.get();
  frames_manager()->AddWebFrame(std::move(replacement_frame));

  // Polling state was reset so `AwaitNextMessage()` polls the replacement
  // frame, and the old pipe ID was cleared.
  facade()->AwaitNextMessage();
  EXPECT_EQ(kExpectedFetchNextMessageScript,
            replacement_frame_ptr->GetLastJavaScriptCall());

  base::Value write_result =
      HandleMessage(BuildWriteMessage(static_cast<int>(handle1), kBase64ABCD));
  ASSERT_TRUE(write_result.is_int());
  EXPECT_EQ(static_cast<int>(MOJO_RESULT_INVALID_ARGUMENT),
            write_result.GetInt());
}

// Tests that if the main frame is removed re-entrantly inside a
// `BindInterface` callback during `HandleMojoMessage()`, the reply is dropped
// safely and polling does not re-arm.
TEST_F(MojoFacadeTest,
       FrameRemovalDuringHandleMojoMessageDropsReplyAndStopsPolling) {
  uint32_t handle0 = 0;
  uint32_t handle1 = 0;
  CreateMessagePipe(&handle0, &handle1);

  web_state().GetInterfaceBinderForMainFrame()->AddInterface(
      kFakeInterfaceName,
      base::BindRepeating(&MojoFacadeTest::ReplaceMainFrameOnBind,
                          base::Unretained(this), "evilframe",
                          url::Origin::Create(GURL("https://evil.com/"))));

  PollOnceWithResult(BuildMessageEnvelope(
      7, BuildBindInterfaceMessage(kFakeInterfaceName,
                                   static_cast<int>(handle0))));

  // The original frame was destroyed before `SendMojoMessageResponse` ran,
  // and neither `messageReceived` nor a second poll was sent to the new
  // untrusted frame.
  ASSERT_NE(nullptr, main_frame());
  EXPECT_EQ("evilframe", main_frame()->GetFrameId());
  EXPECT_TRUE(main_frame()->GetLastJavaScriptCall().empty());
}

// Tests that replacing the main frame with another allowed-origin frame inside
// a `BindInterface` callback does not re-arm polling on the new frame.
TEST_F(MojoFacadeTest,
       AllowedFrameReplacementDuringHandleMojoMessageDoesNotReArmPolling) {
  uint32_t handle0 = 0;
  uint32_t handle1 = 0;
  CreateMessagePipe(&handle0, &handle1);

  web_state().GetInterfaceBinderForMainFrame()->AddInterface(
      kFakeInterfaceName,
      base::BindRepeating(&MojoFacadeTest::ReplaceMainFrameOnBind,
                          base::Unretained(this), "replacementframe",
                          allowed_origin()));

  PollOnceWithResult(BuildMessageEnvelope(
      7, BuildBindInterfaceMessage(kFakeInterfaceName,
                                   static_cast<int>(handle0))));

  ASSERT_NE(nullptr, main_frame());
  EXPECT_EQ("replacementframe", main_frame()->GetFrameId());
  EXPECT_TRUE(main_frame()->GetLastJavaScriptCall().empty());
}

// Tests that destroying `MojoFacade` re-entrantly inside a `BindInterface`
// callback does not re-arm polling or touch destroyed state.
TEST_F(MojoFacadeTest,
       FacadeDestructionDuringHandleMojoMessageDoesNotReArmPolling) {
  StandaloneFacade env;
  FakeWebFrame* frame =
      env.AddFrame("mainFrame", /*is_main_frame=*/true, allowed_origin());
  env.InitFacade(allowed_origin());

  ASSERT_TRUE(
      TryHandleMessage(&*env.facade, BuildCreateMessagePipeMessage(1, 2), 0)
          .has_value());

  bool callback_invoked = false;
  env.web_state.GetInterfaceBinderForMainFrame()->AddInterface(
      kFakeInterfaceName, base::BindRepeating(
                              [](StandaloneFacade* target_env, bool* invoked,
                                 mojo::GenericPendingReceiver* receiver) {
                                *invoked = true;
                                target_env->facade.reset();
                              },
                              &env, &callback_invoked));

  PollOnceWithResult(&*env.facade, frame,
                     BuildMessageEnvelope(
                         8, BuildBindInterfaceMessage(kFakeInterfaceName, 1)));

  EXPECT_TRUE(callback_invoked);
  EXPECT_FALSE(env.facade.has_value());
  // Expect only the initial poll and the `messageReceived` reply; polling must
  // not re-arm after `MojoFacade` destruction.
  EXPECT_EQ(2u, frame->GetJavaScriptCallHistory().size());
  EXPECT_EQ(kExpectedMessageReceivedScript, frame->GetLastJavaScriptCall());
}

}  // namespace web
