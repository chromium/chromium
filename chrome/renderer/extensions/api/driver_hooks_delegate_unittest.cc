// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/renderer/extensions/api/driver_hooks_delegate.h"

#include <memory>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/common/chrome_switches.h"
#include "components/bidi_mapper/features.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/api/messaging/message.h"
#include "extensions/common/api/messaging/port_id.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/mojom/context_type.mojom.h"
#include "extensions/common/mojom/frame.mojom.h"
#include "extensions/common/mojom/message_port.mojom.h"
#include "extensions/renderer/api/messaging/message_target.h"
#include "extensions/renderer/api/messaging/mock_message_port_host.h"
#include "extensions/renderer/api/messaging/native_renderer_messaging_service.h"
#include "extensions/renderer/bindings/api_binding_test_util.h"
#include "extensions/renderer/native_extension_bindings_system.h"
#include "extensions/renderer/native_extension_bindings_system_test_base.h"
#include "extensions/renderer/script_context.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-exception.h"
#include "v8/include/v8-function.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-object.h"
#include "v8/include/v8-primitive.h"
#include "v8/include/v8-value.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS));

namespace extensions {

namespace {

using ::testing::_;

void ExpectThrows(v8::Local<v8::Context> context, const char* script) {
  SCOPED_TRACE(script);
  v8::Isolate* isolate = v8::Isolate::GetCurrent();
  v8::Local<v8::Function> fn = FunctionFromString(context, script);
  v8::TryCatch try_catch(isolate);
  v8::MaybeLocal<v8::Value> result =
      fn->Call(context, v8::Undefined(isolate), 0, nullptr);
  EXPECT_TRUE(result.IsEmpty());
  EXPECT_TRUE(try_catch.HasCaught());
}

}  // namespace

class DriverHooksDelegateTest : public NativeExtensionBindingsSystemUnittest {
 public:
  DriverHooksDelegateTest() {
    command_line_.GetProcessCommandLine()->AppendSwitch(
        switches::kExtensionDriverApi);
    feature_list_.InitAndEnableFeature(
        bidi_mapper::features::kChromeDriverExtensionApi);
  }

 protected:
  void SetUp() override {
    NativeExtensionBindingsSystemUnittest::SetUp();

    bindings_system()->api_system()->RegisterHooksDelegate(
        "driver", std::make_unique<DriverHooksDelegate>(
                      bindings_system()->messaging_service()));

    extension_ = ExtensionBuilder("test")
                     .SetManifestVersion(3)
                     .AddAPIPermission("driver")
                     .Build();
    RegisterExtension(extension_);

    v8::HandleScope handle_scope(isolate());
    v8::Local<v8::Context> context = MainContext();
    script_context_ = CreateScriptContext(
        context, extension_.get(), mojom::ContextType::kPrivilegedExtension);
    script_context_->set_url(extension_->url());
    bindings_system()->UpdateBindingsForContext(script_context_);
  }

  void TearDown() override {
    if (script_context_) {
      messaging_service()->InvalidatePorts(script_context_);
      script_context_ = nullptr;
    }
    extension_.reset();
    NativeExtensionBindingsSystemUnittest::TearDown();
  }

  bool UseStrictIPCMessageSender() override { return true; }

  NativeRendererMessagingService* messaging_service() {
    return bindings_system()->messaging_service();
  }

  // Calls chrome.driver.connect(), binds the resulting Mojo endpoints to
  // `port_remote` and `port_host`, and returns the JS `runtime.Port` object.
  v8::Local<v8::Object> OpenPort(
      v8::Local<v8::Context> context,
      int expected_port_number,
      mojo::AssociatedRemote<mojom::MessagePort>* port_remote,
      MockMessagePortHost* port_host) {
    const PortId expected_port_id(script_context_->context_id(),
                                  expected_port_number, /*is_opener=*/true,
                                  mojom::SerializationFormat::kJson);
    EXPECT_CALL(*ipc_message_sender(),
                SendOpenMessageChannel(script_context_.get(), expected_port_id,
                                       MessageTarget::ForDriver(),
                                       mojom::ChannelType::kNative, "", _, _))
        .WillOnce(
            [port_remote, port_host](
                ScriptContext*, const PortId&, const MessageTarget&,
                mojom::ChannelType, const std::string&,
                mojo::PendingAssociatedRemote<mojom::MessagePort> port,
                mojo::PendingAssociatedReceiver<mojom::MessagePortHost> host) {
              port.EnableUnassociatedUsage();
              host.EnableUnassociatedUsage();
              if (port_remote) {
                port_remote->Bind(std::move(port));
              }
              if (port_host) {
                port_host->BindReceiver(std::move(host));
              }
            });

    v8::Local<v8::Function> connect = FunctionFromString(
        context, "(function() { return chrome.driver.connect(); })");
    v8::Local<v8::Value> value = RunFunction(connect, context, 0, nullptr);
    ::testing::Mock::VerifyAndClearExpectations(ipc_message_sender());
    EXPECT_FALSE(value.IsEmpty());
    if (value.IsEmpty()) {
      return v8::Local<v8::Object>();
    }
    EXPECT_TRUE(value->IsObject());
    if (!value->IsObject()) {
      return v8::Local<v8::Object>();
    }
    return value.As<v8::Object>();
  }

 private:
  base::test::ScopedCommandLine command_line_;
  base::test::ScopedFeatureList feature_list_;
  raw_ptr<ScriptContext> script_context_ = nullptr;
  scoped_refptr<const Extension> extension_;
};

TEST_F(DriverHooksDelegateTest, ConnectReturnsRuntimePort) {
  v8::HandleScope handle_scope(isolate());
  v8::Local<v8::Context> context = MainContext();

  mojo::AssociatedRemote<mojom::MessagePort> port_remote;
  MockMessagePortHost port_host;
  v8::Local<v8::Object> port = OpenPort(context, 0, &port_remote, &port_host);

  v8::Local<v8::Function> inspect = FunctionFromString(context,
                                                       R"((function(port) {
           return {
             name: port.name,
             hasSender: port.sender !== undefined,
             postMessage: typeof port.postMessage,
             disconnect: typeof port.disconnect,
             onMessage: typeof port.onMessage.addListener,
             onDisconnect: typeof port.onDisconnect.addListener,
           };
         }))");
  v8::Local<v8::Value> argv[] = {port};
  EXPECT_EQ(V8ToString(RunFunction(inspect, context, 1, argv), context),
            R"({"disconnect":"function","hasSender":false,"name":"",)"
            R"("onDisconnect":"function","onMessage":"function",)"
            R"("postMessage":"function"})");

  // Consecutive connect() calls allocate distinct port numbers.
  mojo::AssociatedRemote<mojom::MessagePort> second_remote;
  MockMessagePortHost second_host;
  v8::Local<v8::Object> second_port =
      OpenPort(context, 1, &second_remote, &second_host);
  EXPECT_FALSE(second_port->StrictEquals(port));
}

TEST_F(DriverHooksDelegateTest, ConnectRejectsArguments) {
  v8::HandleScope handle_scope(isolate());
  v8::Local<v8::Context> context = MainContext();

  ExpectThrows(context, "(function() { chrome.driver.connect(1); })");
  ExpectThrows(context, "(function() { chrome.driver.connect({}); })");
  ExpectThrows(context, "(function() { chrome.driver.connect(() => {}); })");
}

TEST_F(DriverHooksDelegateTest, PortUsesJsonSerializationAndEvents) {
  v8::HandleScope handle_scope(isolate());
  v8::Local<v8::Context> context = MainContext();

  mojo::AssociatedRemote<mojom::MessagePort> port_remote;
  MockMessagePortHost port_host;
  v8::Local<v8::Object> port = OpenPort(context, 0, &port_remote, &port_host);

  // Outgoing messages are serialized as JSON.
  base::RunLoop post_loop;
  std::string posted_json;
  EXPECT_CALL(port_host, PostMessage(_)).WillOnce([&](Message message) {
    EXPECT_EQ(message.format(), mojom::SerializationFormat::kJson);
    posted_json = message.data();
    post_loop.Quit();
  });
  v8::Local<v8::Function> post = FunctionFromString(context,
                                                    R"((function(port) {
           port.postMessage({id: 1, method: 'session.status', params: {}});
         }))");
  v8::Local<v8::Value> argv[] = {port};
  RunFunction(post, context, 1, argv);
  post_loop.Run();
  EXPECT_EQ(posted_json, R"({"id":1,"method":"session.status","params":{}})");

  // Non-serializable values throw synchronously without sending an IPC.
  v8::Local<v8::Function> post_invalid = FunctionFromString(context,
                                                            R"((function(port) {
           const cyclic = {};
           cyclic.self = cyclic;
           const cases = [cyclic, () => {}, 1n];
           return cases.every(value => {
             try {
               port.postMessage(value);
               return false;
             } catch {
               return true;
             }
           });
         }))");
  EXPECT_EQ(V8ToString(RunFunction(post_invalid, context, 1, argv), context),
            "true");
}

TEST_F(DriverHooksDelegateTest, PortReceivesMessagesAndDisconnectError) {
  v8::HandleScope handle_scope(isolate());
  v8::Local<v8::Context> context = MainContext();

  mojo::AssociatedRemote<mojom::MessagePort> port_remote;
  MockMessagePortHost port_host;
  v8::Local<v8::Object> port = OpenPort(context, 0, &port_remote, &port_host);

  v8::Local<v8::Function> listen = FunctionFromString(context,
                                                      R"((function(port) {
           globalThis.received = [];
           port.onMessage.addListener((msg, p) => {
             globalThis.received.push({samePort: p === port, msg});
           });
           port.onDisconnect.addListener(p => {
             globalThis.received.push({
               disconnected: true,
               samePort: p === port,
               error: chrome.runtime.lastError?.message ?? null,
             });
           });
         }))");
  v8::Local<v8::Value> argv[] = {port};
  RunFunction(listen, context, 1, argv);

  port_remote->DeliverMessage(
      Message(R"({"type":"success","id":1,"result":{"ready":true}})",
              /*user_gesture=*/false));
  // Malformed JSON is ignored safely (ChannelType::kNative fail-safe parsing).
  port_remote->DeliverMessage(Message("{not valid json", false));
  port_remote->DispatchDisconnect("Failed to start WebDriver BiDi.");
  port_remote.FlushForTesting();

  v8::Local<v8::Function> get_received = FunctionFromString(
      context, "(function() { return globalThis.received; })");
  EXPECT_EQ(V8ToString(RunFunction(get_received, context, 0, nullptr), context),
            R"([{"msg":{"id":1,"result":{"ready":true},"type":"success"},)"
            R"("samePort":true},)"
            R"({"disconnected":true,"error":"Failed to start WebDriver BiDi.",)"
            R"("samePort":true}])");

  // Posting after disconnect throws synchronously.
  v8::Local<v8::Function> post_after_close =
      FunctionFromString(context,
                         R"((function(port) {
           try {
             port.postMessage({id: 2});
             return 'no-throw';
           } catch (e) {
             return e.message;
           }
         }))");
  EXPECT_EQ(
      V8ToString(RunFunction(post_after_close, context, 1, argv), context),
      R"("Attempting to use a disconnected port object")");
}

TEST_F(DriverHooksDelegateTest, MessagesBeforeListenerAreDropped) {
  v8::HandleScope handle_scope(isolate());
  v8::Local<v8::Context> context = MainContext();

  mojo::AssociatedRemote<mojom::MessagePort> port_remote;
  MockMessagePortHost port_host;
  v8::Local<v8::Object> port = OpenPort(context, 0, &port_remote, &port_host);
  ASSERT_FALSE(port.IsEmpty());

  // Deliver a message before any listener is attached and flush the Mojo pipe
  // so it is guaranteed to be processed by the port before addListener().
  port_remote->DeliverMessage(
      Message(R"({"type":"success","id":1,"result":{}})",
              /*user_gesture=*/false));
  port_remote.FlushForTesting();

  v8::Local<v8::Function> listen = FunctionFromString(context,
                                                      R"((function(port) {
           globalThis.received = [];
           port.onMessage.addListener(msg => globalThis.received.push(msg));
         }))");
  v8::Local<v8::Value> argv[] = {port};
  RunFunction(listen, context, 1, argv);

  port_remote->DeliverMessage(
      Message(R"({"type":"success","id":2,"result":{}})",
              /*user_gesture=*/false));
  port_remote.FlushForTesting();

  v8::Local<v8::Function> get_received = FunctionFromString(
      context, "(function() { return globalThis.received; })");
  EXPECT_EQ(V8ToString(RunFunction(get_received, context, 0, nullptr), context),
            R"([{"id":2,"result":{},"type":"success"}])");
}

TEST_F(DriverHooksDelegateTest, DisconnectDoesNotFireOnDisconnect) {
  v8::HandleScope handle_scope(isolate());
  v8::Local<v8::Context> context = MainContext();

  mojo::AssociatedRemote<mojom::MessagePort> port_remote;
  MockMessagePortHost port_host;
  v8::Local<v8::Object> port = OpenPort(context, 0, &port_remote, &port_host);

  base::RunLoop close_loop;
  EXPECT_CALL(port_host, ClosePort(/*close_channel=*/true, _))
      .WillOnce(
          [&](bool, const std::optional<std::string>&) { close_loop.Quit(); });

  v8::Local<v8::Function> disconnect = FunctionFromString(context,
                                                          R"((function(port) {
           let fired = false;
           port.onDisconnect.addListener(() => { fired = true; });
           port.disconnect();
           port.disconnect();
           return fired;
         }))");
  v8::Local<v8::Value> argv[] = {port};
  EXPECT_EQ(V8ToString(RunFunction(disconnect, context, 1, argv), context),
            "false");
  close_loop.Run();
}

TEST_F(DriverHooksDelegateTest, GetNavigableIdAndGetTabIdPassThrough) {
  v8::HandleScope handle_scope(isolate());
  v8::Local<v8::Context> context = MainContext();

  // Invalid argument shapes fail synchronously before sending any IPC.
  ExpectThrows(context, "(function() { chrome.driver.getNavigableId(); })");
  ExpectThrows(context, "(function() { chrome.driver.getNavigableId('42'); })");
  ExpectThrows(context, "(function() { chrome.driver.getTabId(); })");
  ExpectThrows(context, "(function() { chrome.driver.getTabId(42); })");
  EXPECT_FALSE(has_last_params());

  v8::Local<v8::Function> get_navigable = FunctionFromString(
      context, "(function() { return chrome.driver.getNavigableId(42); })");
  v8::Local<v8::Value> nav_result =
      RunFunction(get_navigable, context, 0, nullptr);
  EXPECT_TRUE(nav_result->IsPromise());
  ASSERT_TRUE(has_last_params());
  EXPECT_EQ(last_params().name, "driver.getNavigableId");
  EXPECT_EQ(last_params().arguments.size(), 1u);
  EXPECT_EQ(last_params().arguments[0].GetIfInt(), 42);

  v8::Local<v8::Function> get_tab = FunctionFromString(
      context, "(function() { return chrome.driver.getTabId('DEADBEEF'); })");
  v8::Local<v8::Value> tab_result = RunFunction(get_tab, context, 0, nullptr);
  EXPECT_TRUE(tab_result->IsPromise());
  ASSERT_TRUE(has_last_params());
  EXPECT_EQ(last_params().name, "driver.getTabId");
  EXPECT_EQ(last_params().arguments.size(), 1u);
  ASSERT_TRUE(last_params().arguments[0].is_string());
  EXPECT_EQ(last_params().arguments[0].GetString(), "DEADBEEF");
}

}  // namespace extensions
