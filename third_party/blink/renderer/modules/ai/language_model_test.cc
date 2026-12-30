// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/language_model.h"

#include <memory>
#include <optional>

#include "base/functional/callback_helpers.h"
#include "base/notreached.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/values.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/on_device_model/public/cpp/tool_validation.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/ai/ai_language_model.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom-blink-test-utils.h"
#include "third_party/blink/public/mojom/ai/model_streaming_responder.mojom-blink.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/web_v8_value_converter.h"
#include "third_party/blink/renderer/bindings/core/v8/native_value_traits_impl.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_exception.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_readable_stream_read_result.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_append_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_clone_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_create_core_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_create_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_expected.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_message.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_message_content.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_message_type.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_prompt_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_sampling_mode.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_thinking_effort.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_tool_declaration.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_tool_result_content.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_tool_result_type.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_blob_htmlcanvaselement_htmlimageelement_htmlvideoelement_imagebitmap_imagedata_offscreencanvas_svgimageelement_videoframe.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_language_model_message_value.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_language_model_prompt.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_languagemodelmessagecontentsequence_string.h"
#include "third_party/blink/renderer/core/dom/abort_controller.h"
#include "third_party/blink/renderer/core/dom/abort_signal.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/imagebitmap/image_bitmap.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/inspector/console_message_storage.h"
#include "third_party/blink/renderer/core/inspector/inspector_issue_storage.h"
#include "third_party/blink/renderer/core/inspector/protocol/audits.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/streams/readable_stream.h"
#include "third_party/blink/renderer/modules/ai/ai_metrics.h"
#include "third_party/blink/renderer/modules/ai/exception_helpers.h"
#include "third_party/blink/renderer/modules/ai/language_model_tool_call.h"
#include "third_party/blink/renderer/modules/ai/language_model_tool_success.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/to_blink_string.h"
#include "third_party/blink/renderer/platform/graphics/unaccelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/skia/include/core/SkSurface.h"

namespace blink {

class MockAILanguageModel : public mojom::blink::AILanguageModel {
 public:
  explicit MockAILanguageModel(
      mojo::PendingReceiver<mojom::blink::AILanguageModel> receiver)
      : receiver_(this, std::move(receiver)) {}

  void Prompt(Vector<mojom::blink::AILanguageModelPromptPtr> prompt,
              on_device_model::mojom::blink::ResponseConstraintPtr constraint,
              std::optional<mojom::blink::AILanguageModelThinkingEffort>
                  thinking_effort,
              mojo::PendingRemote<mojom::blink::ModelStreamingResponder>
                  pending_responder) override {
    last_prompts_ = std::move(prompt);
    last_thinking_effort_ = thinking_effort;
    call_count_++;
    if (reset_client_on_call_) {
      pending_responder.reset();
    } else if (hold_responders_) {
      held_responders_.emplace_back(std::move(pending_responder));
    } else {
      mojo::Remote<mojom::blink::ModelStreamingResponder> responder(
          std::move(pending_responder));
      responder->OnStreaming("Hello response");
      responder->OnCompletion(nullptr);
    }
  }
  void Append(Vector<mojom::blink::AILanguageModelPromptPtr> prompt,
              mojo::PendingRemote<mojom::blink::ModelStreamingResponder> client)
      override {
    last_prompts_ = std::move(prompt);
    call_count_++;
    if (reset_client_on_call_) {
      client.reset();
    }
  }
  void MeasureInputUsage(Vector<mojom::blink::AILanguageModelPromptPtr> prompt,
                         MeasureInputUsageCallback callback) override {
    last_prompts_ = std::move(prompt);
    call_count_++;
    if (reset_client_on_call_) {
      receiver_.reset();
    } else {
      std::move(callback).Run(0);
    }
  }
  void Destroy() override {}
  void Fork(
      mojo::PendingRemote<mojom::blink::AIManagerCreateLanguageModelClient>
          client) override {
    if (reset_client_on_call_) {
      client.reset();
      return;
    }
    if (fork_info_) {
      mojo::PendingRemote<mojom::blink::AILanguageModel> pending_remote;
      forked_model_ = std::make_unique<MockAILanguageModel>(
          pending_remote.InitWithNewPipeAndPassReceiver());
      mojo::Remote<mojom::blink::AIManagerCreateLanguageModelClient>(
          std::move(client))
          ->OnResult(std::move(pending_remote), fork_info_.Clone());
    }
  }

  Vector<mojom::blink::AILanguageModelPromptPtr> last_prompts_;
  std::optional<mojom::blink::AILanguageModelThinkingEffort>
      last_thinking_effort_;
  int call_count_ = 0;
  bool reset_client_on_call_ = false;
  // When set, Prompt() keeps its responder in `held_responders_`, in call
  // order, instead of replying, so that tests can script each response.
  bool hold_responders_ = false;
  Vector<mojo::Remote<mojom::blink::ModelStreamingResponder>> held_responders_;
  // When set, Fork() creates `forked_model_` and reports this info for it.
  mojom::blink::AILanguageModelInstanceInfoPtr fork_info_;
  std::unique_ptr<MockAILanguageModel> forked_model_;
  mojo::Receiver<mojom::blink::AILanguageModel> receiver_;
};

class MockAIManager : public mojom::blink::AIManagerInterceptorForTesting {
 public:
  MockAIManager() = default;
  ~MockAIManager() override = default;

  mojom::blink::AIManager* GetForwardingInterface() override { NOTREACHED(); }

  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.reset();
    receiver_.Bind(
        mojo::PendingReceiver<mojom::blink::AIManager>(std::move(handle)));
  }

  void CanCreateLanguageModel(
      mojom::blink::AILanguageModelCreateOptionsPtr options,
      CanCreateLanguageModelCallback callback) override {
    last_can_create_options_ = std::move(options);
    std::move(callback).Run(can_create_result_);
  }

  void CreateLanguageModel(
      mojo::PendingRemote<mojom::blink::AIManagerCreateLanguageModelClient>
          client,
      mojom::blink::AILanguageModelCreateOptionsPtr options,
      mojo::PendingRemote<on_device_model::mojom::blink::DownloadObserver>
          monitor) override {
    last_create_options_ = std::move(options);
    mojo::PendingRemote<mojom::blink::AILanguageModel> pending_remote;
    mock_language_model_ = std::make_unique<MockAILanguageModel>(
        pending_remote.InitWithNewPipeAndPassReceiver());
    auto info = mojom::blink::AILanguageModelInstanceInfo::New();
    info->sampling_params =
        mojom::blink::AILanguageModelSamplingParams::New(3, 1.0f);
    mojo::Remote<mojom::blink::AIManagerCreateLanguageModelClient>(
        std::move(client))
        ->OnResult(std::move(pending_remote), std::move(info));
  }

  mojom::blink::ModelAvailabilityCheckResult can_create_result_ =
      mojom::blink::ModelAvailabilityCheckResult::kAvailable;
  mojom::blink::AILanguageModelCreateOptionsPtr last_can_create_options_;
  mojom::blink::AILanguageModelCreateOptionsPtr last_create_options_;
  std::unique_ptr<MockAILanguageModel> mock_language_model_;
  mojo::Receiver<mojom::blink::AIManager> receiver_{this};
};

namespace {

// Converts any value to an empty object. The converters otherwise available to
// unit tests do not support the dictionaries that hold tool call arguments.
class EmptyObjectV8ValueConverter : public WebV8ValueConverter {
 public:
  void SetDateAllowed(bool val) override {}
  void SetRegExpAllowed(bool val) override {}
  v8::Local<v8::Value> ToV8Value(base::ValueView value,
                                 v8::Local<v8::Context> context) override {
    return v8::Object::New(v8::Isolate::GetCurrent());
  }
  std::unique_ptr<base::Value> FromV8Value(
      v8::Local<v8::Value> value,
      v8::Local<v8::Context> context) override {
    return nullptr;
  }
};

// Lets tool calls received from the model be converted to script values.
class ToolCallTestingPlatform : public TestingPlatformSupport {
 public:
  std::unique_ptr<WebV8ValueConverter> CreateWebV8ValueConverter() override {
    return std::make_unique<EmptyObjectV8ValueConverter>();
  }
};

Vector<mojom::blink::ToolCallPtr> MakeToolCalls(const String& call_id) {
  Vector<mojom::blink::ToolCallPtr> tool_calls;
  tool_calls.push_back(
      mojom::blink::ToolCall::New(call_id, "get_weather", base::DictValue()));
  return tool_calls;
}

// Describes each item of a prompt() result that is a message content sequence:
// the call id for a tool call, and the type (e.g. "text") for anything else.
Vector<String> DescribePromptResult(ScriptState* script_state,
                                    const ScriptValue& result) {
  Vector<String> description;
  for (const auto& content :
       NativeValueTraits<IDLSequence<LanguageModelMessageContent>>::NativeValue(
           script_state->GetIsolate(), result.V8Value(), ASSERT_NO_EXCEPTION)) {
    description.push_back(
        content->value()->IsLanguageModelToolCall()
            ? content->value()->GetAsLanguageModelToolCall()->callId()
            : content->type().AsString());
  }
  return description;
}

// Creates an object with an enumerable own getter property that invokes
// `callback` and returns a serializable string.
v8::Local<v8::Object> CreateObjectWithGetter(ScriptState* script_state,
                                             base::RepeatingClosure* callback) {
  v8::Isolate* isolate = script_state->GetIsolate();
  v8::Local<v8::Context> context = script_state->GetContext();
  v8::Local<v8::Function> getter =
      v8::FunctionTemplate::New(
          isolate,
          [](const v8::FunctionCallbackInfo<v8::Value>& info) {
            static_cast<base::RepeatingClosure*>(
                info.Data().As<v8::External>()->Value(
                    v8::kExternalPointerTypeTagDefault))
                ->Run();
            info.GetReturnValue().Set(V8String(info.GetIsolate(), "ok"));
          },
          v8::External::New(isolate, callback,
                            v8::kExternalPointerTypeTagDefault))
          ->GetFunction(context)
          .ToLocalChecked();
  v8::Local<v8::Object> object = v8::Object::New(isolate);
  object->SetAccessorProperty(V8String(isolate, "trigger"), getter, {},
                              v8::None);
  return object;
}

LanguageModelMessage* CreateToolCallMessage(ScriptState* script_state,
                                            v8::Local<v8::Value> arguments) {
  auto* tool_call = MakeGarbageCollected<LanguageModelToolCall>(
      "call-1", "lookup", ScriptValue(script_state->GetIsolate(), arguments));
  auto* content = MakeGarbageCollected<LanguageModelMessageContent>();
  content->setType(
      V8LanguageModelMessageType(V8LanguageModelMessageType::Enum::kToolCall));
  content->setValue(
      MakeGarbageCollected<V8LanguageModelMessageValue>(tool_call));
  HeapVector<Member<LanguageModelMessageContent>> content_sequence;
  content_sequence.push_back(content);
  auto* message = MakeGarbageCollected<LanguageModelMessage>();
  message->setRole(
      V8LanguageModelMessageRole(V8LanguageModelMessageRole::Enum::kAssistant));
  message->setContent(
      MakeGarbageCollected<V8UnionLanguageModelMessageContentSequenceOrString>(
          std::move(content_sequence)));
  return message;
}

LanguageModelMessage* CreateToolResponseMessage(
    ScriptState* script_state,
    v8::Local<v8::Value> result_value) {
  auto* result_item =
      LanguageModelToolResultContent::Create(script_state->GetIsolate());
  result_item->setType(V8LanguageModelToolResultType::Enum::kObject);
  result_item->setValue(ScriptValue(script_state->GetIsolate(), result_value));
  HeapVector<Member<LanguageModelToolResultContent>> result_items;
  result_items.push_back(result_item);
  auto* tool_success = MakeGarbageCollected<LanguageModelToolSuccess>(
      "call-1", "lookup", result_items);
  auto* content = MakeGarbageCollected<LanguageModelMessageContent>();
  content->setType(V8LanguageModelMessageType(
      V8LanguageModelMessageType::Enum::kToolResponse));
  content->setValue(
      MakeGarbageCollected<V8LanguageModelMessageValue>(tool_success));
  HeapVector<Member<LanguageModelMessageContent>> content_sequence;
  content_sequence.push_back(content);
  auto* message = MakeGarbageCollected<LanguageModelMessage>();
  message->setRole(
      V8LanguageModelMessageRole(V8LanguageModelMessageRole::Enum::kUser));
  message->setContent(
      MakeGarbageCollected<V8UnionLanguageModelMessageContentSequenceOrString>(
          std::move(content_sequence)));
  return message;
}

// Minimal recursive converter for the literal test schemas below. It performs
// no cycle detection or recursion-depth limiting and does not replicate full
// production V8-to-base::Value conversion semantics; extend it before reusing
// in tests with cyclic objects or stateful getters.
std::unique_ptr<base::Value> ConvertV8ValueForTest(
    v8::Local<v8::Value> value,
    v8::Local<v8::Context> context) {
  v8::Isolate* isolate = v8::Isolate::GetCurrent();
  if (value->IsString()) {
    return std::make_unique<base::Value>(
        ToBlinkString<String>(isolate, value.As<v8::String>(),
                              ExternalMode::kDoNotExternalize)
            .Utf8());
  }
  if (value->IsBoolean()) {
    return std::make_unique<base::Value>(value.As<v8::Boolean>()->Value());
  }
  if (value->IsNumber()) {
    return std::make_unique<base::Value>(value.As<v8::Number>()->Value());
  }
  if (value->IsArray()) {
    v8::Local<v8::Array> arr = value.As<v8::Array>();
    base::ListValue list;
    for (uint32_t i = 0; i < arr->Length(); ++i) {
      v8::Local<v8::Value> elem;
      if (!arr->Get(context, i).ToLocal(&elem)) {
        return nullptr;
      }
      auto converted = ConvertV8ValueForTest(elem, context);
      if (!converted) {
        return nullptr;
      }
      list.Append(std::move(*converted));
    }
    return std::make_unique<base::Value>(std::move(list));
  }
  if (value->IsObject()) {
    v8::Local<v8::Object> obj = value.As<v8::Object>();
    v8::Local<v8::Array> keys;
    if (!obj->GetOwnPropertyNames(context).ToLocal(&keys)) {
      return nullptr;
    }
    base::DictValue dict;
    for (uint32_t i = 0; i < keys->Length(); ++i) {
      v8::Local<v8::Value> key_val;
      if (!keys->Get(context, i).ToLocal(&key_val) || !key_val->IsString()) {
        return nullptr;
      }
      v8::Local<v8::Value> prop_val;
      if (!obj->Get(context, key_val).ToLocal(&prop_val)) {
        return nullptr;
      }
      if (prop_val->IsUndefined()) {
        continue;
      }
      auto converted = ConvertV8ValueForTest(prop_val, context);
      if (!converted) {
        return nullptr;
      }
      dict.Set(ToBlinkString<String>(isolate, key_val.As<v8::String>(),
                                     ExternalMode::kDoNotExternalize)
                   .Utf8(),
               std::move(*converted));
    }
    return std::make_unique<base::Value>(std::move(dict));
  }
  return std::make_unique<base::Value>();
}

class RecursiveV8ValueConverter : public WebV8ValueConverter {
 public:
  void SetDateAllowed(bool val) override {}
  void SetRegExpAllowed(bool val) override {}
  v8::Local<v8::Value> ToV8Value(base::ValueView value,
                                 v8::Local<v8::Context> context) override {
    return v8::Object::New(v8::Isolate::GetCurrent());
  }
  std::unique_ptr<base::Value> FromV8Value(
      v8::Local<v8::Value> value,
      v8::Local<v8::Context> context) override {
    return ConvertV8ValueForTest(value, context);
  }
};

class ToolValidationTestingPlatform : public TestingPlatformSupport {
 public:
  std::unique_ptr<WebV8ValueConverter> CreateWebV8ValueConverter() override {
    return std::make_unique<RecursiveV8ValueConverter>();
  }
};

}  // namespace

template <typename IDLType>
DOMException* GetRejectedDOMException(ScriptState* script_state,
                                      ScriptPromise<IDLType> promise) {
  ScriptPromiseTester tester(script_state, promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());
  auto* dom_exception = V8DOMException::ToWrappable(script_state->GetIsolate(),
                                                    tester.Value().V8Value());
  EXPECT_TRUE(dom_exception);
  return dom_exception;
}

template <typename IDLType>
DOMExceptionCode GetRejectedExceptionCode(ScriptState* script_state,
                                          ScriptPromise<IDLType> promise) {
  DOMException* dom_exception =
      GetRejectedDOMException(script_state, std::move(promise));
  return static_cast<DOMExceptionCode>(dom_exception->code());
}

class LanguageModelTest : public testing::Test {
 public:
  LanguageModel* CreateLanguageModel(
      ExecutionContext* context,
      mojom::blink::AILanguageModelInstanceInfoPtr info = nullptr) {
    mojo::PendingRemote<mojom::blink::AILanguageModel> pending_remote;
    mock_remote_ = std::make_unique<MockAILanguageModel>(
        pending_remote.InitWithNewPipeAndPassReceiver());

    if (!info) {
      info = mojom::blink::AILanguageModelInstanceInfo::New();
    }
    return MakeGarbageCollected<LanguageModel>(
        context, std::move(pending_remote),
        context->GetTaskRunner(TaskType::kInternalDefault), std::move(info));
  }

  V8LanguageModelPrompt* CreateEmptySequence() {
    return MakeGarbageCollected<V8LanguageModelPrompt>(
        HeapVector<Member<LanguageModelMessage>>());
  }

  V8LanguageModelPrompt* CreateStringPrompt(const String& prompt) {
    return MakeGarbageCollected<V8LanguageModelPrompt>(prompt);
  }

  V8LanguageModelPrompt* CreateImagePrompt(V8LanguageModelMessageValue* value) {
    auto* content = MakeGarbageCollected<LanguageModelMessageContent>();
    content->setType(
        V8LanguageModelMessageType(V8LanguageModelMessageType::Enum::kImage));
    content->setValue(value);
    HeapVector<Member<LanguageModelMessageContent>> content_sequence;
    content_sequence.push_back(content);

    auto* message = MakeGarbageCollected<LanguageModelMessage>();
    message->setRole(
        V8LanguageModelMessageRole(V8LanguageModelMessageRole::Enum::kUser));
    message->setContent(MakeGarbageCollected<
                        V8UnionLanguageModelMessageContentSequenceOrString>(
        content_sequence));
    HeapVector<Member<LanguageModelMessage>> messages;
    messages.push_back(message);
    return MakeGarbageCollected<V8LanguageModelPrompt>(messages);
  }

  // Creates a session that expects tool call outputs. Its prompt() requests
  // are left for the test to answer via `mock_remote_->held_responders_`.
  LanguageModel* CreateToolUseLanguageModel(ExecutionContext* context) {
    auto info = mojom::blink::AILanguageModelInstanceInfo::New();
    info->output_types = Vector<mojom::blink::AILanguageModelPromptType>{
        mojom::blink::AILanguageModelPromptType::kText,
        mojom::blink::AILanguageModelPromptType::kToolCall};
    LanguageModel* language_model =
        CreateLanguageModel(context, std::move(info));
    mock_remote_->hold_responders_ = true;
    return language_model;
  }

  // Calls prompt() and waits for the request to reach `mock_remote_`, which
  // appends the request's responder to `held_responders_`.
  ScriptPromise<V8LanguageModelPromptResult> StartPrompt(
      ScriptState* script_state,
      LanguageModel* language_model,
      AbortSignal* signal = nullptr) {
    auto* options = LanguageModelPromptOptions::Create();
    if (signal) {
      options->setSignal(signal);
    }
    const wtf_size_t responder_count =
        mock_remote_->held_responders_.size() + 1;
    auto promise =
        language_model->prompt(script_state, CreateStringPrompt("Hello"),
                               options, ASSERT_NO_EXCEPTION);
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return mock_remote_->held_responders_.size() == responder_count;
    }));
    return promise;
  }

  LanguageModel* CreateThinkingLanguageModel(
      ExecutionContext* context,
      mojom::blink::AILanguageModelThinkingEffort effort) {
    auto info = mojom::blink::AILanguageModelInstanceInfo::New();
    info->thinking_effort = effort;
    return CreateLanguageModel(context, std::move(info));
  }

  LanguageModelPromptOptions* CreatePromptOptions(
      V8LanguageModelThinkingEffort::Enum effort,
      AbortSignal* signal = nullptr) {
    auto* options = LanguageModelPromptOptions::Create();
    options->setThinkingEffort(V8LanguageModelThinkingEffort(effort));
    if (signal) {
      options->setSignal(signal);
    }
    return options;
  }

  void ExpectPromptAndStreamingThrow(ScriptState* script_state,
                                     LanguageModel* session,
                                     LanguageModelPromptOptions* options,
                                     DOMExceptionCode expected_code) {
    {
      DummyExceptionStateForTesting exception_state;
      EXPECT_TRUE(session
                      ->prompt(script_state, CreateStringPrompt("hi"), options,
                               exception_state)
                      .IsEmpty());
      EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(), expected_code);
    }
    {
      DummyExceptionStateForTesting exception_state;
      EXPECT_EQ(session->promptStreaming(script_state, CreateStringPrompt("hi"),
                                         options, exception_state),
                nullptr);
      EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(), expected_code);
    }
  }

  // Expects prompt() and promptStreaming() to report `expected_code` through
  // the returned promise and stream, without throwing.
  void ExpectPromptAndStreamingReject(ScriptState* script_state,
                                      LanguageModel* session,
                                      LanguageModelPromptOptions* options,
                                      DOMExceptionCode expected_code) {
    EXPECT_EQ(GetRejectedExceptionCode(
                  script_state,
                  session->prompt(script_state, CreateStringPrompt("hi"),
                                  options, ASSERT_NO_EXCEPTION)),
              expected_code);
    ReadableStream* stream = session->promptStreaming(
        script_state, CreateStringPrompt("hi"), options, ASSERT_NO_EXCEPTION);
    ASSERT_TRUE(stream);
    auto* reader =
        stream->GetDefaultReaderForTesting(script_state, ASSERT_NO_EXCEPTION);
    EXPECT_EQ(
        GetRejectedExceptionCode(
            script_state, reader->read(script_state, ASSERT_NO_EXCEPTION)),
        expected_code);
  }

  [[nodiscard]] static base::ScopedClosureRunner BindMockAIManager(
      V8TestingScope& scope,
      MockAIManager& mock_ai_manager) {
    const BrowserInterfaceBrokerProxy& broker =
        scope.GetExecutionContext()->GetBrowserInterfaceBroker();
    broker.SetBinderForTesting(
        mojom::blink::AIManager::Name_,
        BindRepeating(&MockAIManager::Bind, Unretained(&mock_ai_manager)));
    return base::ScopedClosureRunner(BindOnce(
        [](const BrowserInterfaceBrokerProxy* broker) {
          broker->SetBinderForTesting(mojom::blink::AIManager::Name_, {});
        },
        Unretained(&broker)));
  }

  static Vector<String> GetConsoleWarnings(V8TestingScope& scope) {
    Vector<String> warnings;
    const ConsoleMessageStorage& storage =
        scope.GetPage().GetConsoleMessageStorage();
    for (wtf_size_t i = 0; i < storage.size(); ++i) {
      const ConsoleMessage* message = storage.at(i);
      if (message->GetLevel() == mojom::blink::ConsoleMessageLevel::kWarning) {
        warnings.push_back(message->Message());
      }
    }
    return warnings;
  }

 protected:
  test::TaskEnvironment task_environment_;
  std::unique_ptr<MockAILanguageModel> mock_remote_;
};

TEST_F(LanguageModelTest, EmptyInputSucceeds) {
  V8TestingScope scope;
  LanguageModel* language_model =
      CreateLanguageModel(scope.GetExecutionContext());
  V8LanguageModelPrompt* input = CreateEmptySequence();

  {
    DummyExceptionStateForTesting exception_state;
    language_model->prompt(scope.GetScriptState(), input,
                           LanguageModelPromptOptions::Create(),
                           exception_state);
    EXPECT_FALSE(exception_state.HadException());
  }

  {
    DummyExceptionStateForTesting exception_state;
    language_model->promptStreaming(scope.GetScriptState(), input,
                                    LanguageModelPromptOptions::Create(),
                                    exception_state);
    EXPECT_FALSE(exception_state.HadException());
  }

  {
    DummyExceptionStateForTesting exception_state;
    language_model->append(scope.GetScriptState(), input,
                           LanguageModelAppendOptions::Create(),
                           exception_state);
    EXPECT_FALSE(exception_state.HadException());
  }

  {
    DummyExceptionStateForTesting exception_state;
    language_model->measureContextUsage(scope.GetScriptState(), input,
                                        LanguageModelPromptOptions::Create(),
                                        exception_state);
    EXPECT_FALSE(exception_state.HadException());
  }
}

TEST_F(LanguageModelTest, VerifyMojoConversion) {
  V8TestingScope scope;
  LanguageModel* language_model =
      CreateLanguageModel(scope.GetExecutionContext());

  // Test empty string: prompt("")
  // Should result in 1 message (user role) and 1 empty text content entry.
  {
    DummyExceptionStateForTesting exception_state;
    language_model->prompt(scope.GetScriptState(), CreateStringPrompt(""),
                           LanguageModelPromptOptions::Create(),
                           exception_state);
    EXPECT_TRUE(
        base::test::RunUntil([&]() { return mock_remote_->call_count_ == 1; }));
    ASSERT_EQ(mock_remote_->last_prompts_.size(), 1u);
    EXPECT_EQ(mock_remote_->last_prompts_[0]->role,
              mojom::blink::AILanguageModelPromptRole::kUser);
    ASSERT_EQ(mock_remote_->last_prompts_[0]->content.size(), 1u);
    EXPECT_EQ(mock_remote_->last_prompts_[0]->content[0]->get_text(), "");
  }

  // Test empty sequence: prompt([])
  // Should result in 1 message (user role) and 1 empty text content entry.
  {
    mock_remote_->last_prompts_.clear();
    DummyExceptionStateForTesting exception_state;
    language_model->prompt(scope.GetScriptState(), CreateEmptySequence(),
                           LanguageModelPromptOptions::Create(),
                           exception_state);
    EXPECT_TRUE(
        base::test::RunUntil([&]() { return mock_remote_->call_count_ == 2; }));
    ASSERT_EQ(mock_remote_->last_prompts_.size(), 1u);
    EXPECT_EQ(mock_remote_->last_prompts_[0]->role,
              mojom::blink::AILanguageModelPromptRole::kUser);
    ASSERT_EQ(mock_remote_->last_prompts_[0]->content.size(), 1u);
    EXPECT_EQ(mock_remote_->last_prompts_[0]->content[0]->get_text(), "");
  }

  // Test explicit empty content sequence:
  // prompt([{role: 'user', content: []}])
  // Should result in 1 message (user role) and 1 empty text content entry.
  {
    mock_remote_->last_prompts_.clear();
    auto* message = MakeGarbageCollected<LanguageModelMessage>();
    message->setRole(
        V8LanguageModelMessageRole(V8LanguageModelMessageRole::Enum::kUser));
    message->setContent(MakeGarbageCollected<
                        V8UnionLanguageModelMessageContentSequenceOrString>(
        HeapVector<Member<LanguageModelMessageContent>>()));

    HeapVector<Member<LanguageModelMessage>> messages;
    messages.push_back(message);
    V8LanguageModelPrompt* input =
        MakeGarbageCollected<V8LanguageModelPrompt>(messages);

    DummyExceptionStateForTesting exception_state;
    language_model->prompt(scope.GetScriptState(), input,
                           LanguageModelPromptOptions::Create(),
                           exception_state);
    EXPECT_TRUE(
        base::test::RunUntil([&]() { return mock_remote_->call_count_ == 3; }));
    ASSERT_EQ(mock_remote_->last_prompts_.size(), 1u);
    EXPECT_EQ(mock_remote_->last_prompts_[0]->role,
              mojom::blink::AILanguageModelPromptRole::kUser);
    ASSERT_EQ(mock_remote_->last_prompts_[0]->content.size(), 1u);
    EXPECT_EQ(mock_remote_->last_prompts_[0]->content[0]->get_text(), "");
  }
}

TEST_F(LanguageModelTest, TextPrefixWithoutMultimodalInput) {
  ScopedAIPromptAPIMultimodalInputForTest scoped_multimodal(false);
  V8TestingScope scope;
  LanguageModel* language_model =
      CreateLanguageModel(scope.GetExecutionContext());
  auto* message = MakeGarbageCollected<LanguageModelMessage>();
  message->setRole(
      V8LanguageModelMessageRole(V8LanguageModelMessageRole::Enum::kAssistant));
  message->setContent(
      MakeGarbageCollected<V8UnionLanguageModelMessageContentSequenceOrString>(
          "hello, "));
  message->setPrefix(true);
  HeapVector<Member<LanguageModelMessage>> messages;
  messages.push_back(message);
  auto* input = MakeGarbageCollected<V8LanguageModelPrompt>(messages);

  DummyExceptionStateForTesting exception_state;
  auto promise = language_model->prompt(scope.GetScriptState(), input,
                                        LanguageModelPromptOptions::Create(),
                                        exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();

  EXPECT_EQ(mock_remote_->call_count_, 1);
  ASSERT_EQ(mock_remote_->last_prompts_.size(), 1u);
  const auto& prompt = mock_remote_->last_prompts_[0];
  EXPECT_EQ(prompt->role, mojom::blink::AILanguageModelPromptRole::kAssistant);
  EXPECT_TRUE(prompt->is_prefix);
  ASSERT_EQ(prompt->content.size(), 1u);
  EXPECT_EQ(prompt->content[0]->get_text(), "hello, ");
}

TEST_F(LanguageModelTest, MojoDisconnectPrompt) {
  V8TestingScope scope;
  LanguageModel* language_model =
      CreateLanguageModel(scope.GetExecutionContext());
  mock_remote_->reset_client_on_call_ = true;
  V8LanguageModelPrompt* input = CreateStringPrompt("foobar");
  EXPECT_TRUE(mock_remote_->receiver_.is_bound());

  ScriptState* script_state = scope.GetScriptState();
  DummyExceptionStateForTesting exception_state;
  auto promise = language_model->prompt(script_state, input,
                                        LanguageModelPromptOptions::Create(),
                                        exception_state);

  // Check that the promise will be rejected
  EXPECT_EQ(GetRejectedExceptionCode(script_state, promise),
            DOMExceptionCode::kInvalidStateError);
}

TEST_F(LanguageModelTest, MojoDisconnectPromptStreaming) {
  V8TestingScope scope;
  LanguageModel* language_model =
      CreateLanguageModel(scope.GetExecutionContext());
  mock_remote_->reset_client_on_call_ = true;
  V8LanguageModelPrompt* input = CreateStringPrompt("foobar");
  EXPECT_TRUE(mock_remote_->receiver_.is_bound());

  ScriptState* script_state = scope.GetScriptState();
  DummyExceptionStateForTesting exception_state;
  ReadableStream* stream = language_model->promptStreaming(
      script_state, input, LanguageModelPromptOptions::Create(),
      exception_state);

  // Check that the InvalidStateError is passed to the stream.
  auto* reader =
      stream->GetDefaultReaderForTesting(script_state, ASSERT_NO_EXCEPTION);
  auto read_promise = reader->read(script_state, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(GetRejectedExceptionCode(script_state, read_promise),
            DOMExceptionCode::kInvalidStateError);
}

TEST_F(LanguageModelTest, MojoDisconnectAppend) {
  V8TestingScope scope;
  LanguageModel* language_model =
      CreateLanguageModel(scope.GetExecutionContext());
  mock_remote_->reset_client_on_call_ = true;
  V8LanguageModelPrompt* input = CreateStringPrompt("foobar");
  EXPECT_TRUE(mock_remote_->receiver_.is_bound());

  ScriptState* script_state = scope.GetScriptState();
  DummyExceptionStateForTesting exception_state;
  auto promise = language_model->append(script_state, input,
                                        LanguageModelAppendOptions::Create(),
                                        exception_state);

  // Check that the promise will be rejected
  EXPECT_EQ(GetRejectedExceptionCode(script_state, promise),
            DOMExceptionCode::kInvalidStateError);
}

TEST_F(LanguageModelTest, MojoDisconnectClone) {
  V8TestingScope scope;
  LanguageModel* language_model =
      CreateLanguageModel(scope.GetExecutionContext());
  mock_remote_->reset_client_on_call_ = true;
  EXPECT_TRUE(mock_remote_->receiver_.is_bound());

  ScriptState* script_state = scope.GetScriptState();
  DummyExceptionStateForTesting exception_state;
  auto promise = language_model->clone(
      script_state, LanguageModelCloneOptions::Create(), exception_state);

  // Check that the promise will be rejected
  EXPECT_EQ(GetRejectedExceptionCode(script_state, promise),
            DOMExceptionCode::kInvalidStateError);
}

TEST_F(LanguageModelTest, MojoDisconnectMeasureContextUsage) {
  V8TestingScope scope;
  LanguageModel* language_model =
      CreateLanguageModel(scope.GetExecutionContext());
  mock_remote_->reset_client_on_call_ = true;
  V8LanguageModelPrompt* input = CreateStringPrompt("foobar");
  EXPECT_TRUE(mock_remote_->receiver_.is_bound());

  ScriptState* script_state = scope.GetScriptState();
  DummyExceptionStateForTesting exception_state;
  auto promise = language_model->measureContextUsage(
      script_state, input, LanguageModelPromptOptions::Create(),
      exception_state);

  // Check that the promise will be rejected
  ScriptPromiseTester tester(script_state, promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());
}

TEST_F(LanguageModelTest, PromptStreamingWithFaultyImage) {
  V8TestingScope scope;
  ScopedAIPromptAPIMultimodalInputForTest scoped_multimodal(true);
  auto info = mojom::blink::AILanguageModelInstanceInfo::New();
  info->input_types = Vector<mojom::blink::AILanguageModelPromptType>{
      mojom::blink::AILanguageModelPromptType::kImage};
  LanguageModel* language_model =
      CreateLanguageModel(scope.GetExecutionContext(), std::move(info));

  // HTMLImageElement has no source loaded, so it fails CheckUsability().
  auto* image_element =
      MakeGarbageCollected<HTMLImageElement>(scope.GetDocument());
  auto* message_value =
      MakeGarbageCollected<V8LanguageModelMessageValue>(image_element);
  V8LanguageModelPrompt* input = CreateImagePrompt(message_value);

  ScriptState* script_state = scope.GetScriptState();
  DummyExceptionStateForTesting exception_state;
  ReadableStream* stream = language_model->promptStreaming(
      script_state, input, LanguageModelPromptOptions::Create(),
      exception_state);

  auto* reader =
      stream->GetDefaultReaderForTesting(script_state, ASSERT_NO_EXCEPTION);
  auto read_promise = reader->read(script_state, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(GetRejectedExceptionCode(script_state, read_promise),
            DOMExceptionCode::kInvalidStateError);
}

TEST_F(LanguageModelTest, PromptStreamingWithTaintedImage) {
  V8TestingScope scope;
  ScopedAIPromptAPIMultimodalInputForTest scoped_multimodal(true);
  auto info = mojom::blink::AILanguageModelInstanceInfo::New();
  info->input_types = Vector<mojom::blink::AILanguageModelPromptType>{
      mojom::blink::AILanguageModelPromptType::kImage};
  LanguageModel* language_model =
      CreateLanguageModel(scope.GetExecutionContext(), std::move(info));

  SkImageInfo image_info = SkImageInfo::MakeN32Premul(10, 10);
  sk_sp<SkSurface> surface = SkSurfaces::Raster(image_info);
  auto image =
      UnacceleratedStaticBitmapImage::Create(surface->makeImageSnapshot());
  image->SetOriginClean(false);
  auto* image_bitmap = MakeGarbageCollected<ImageBitmap>(image);
  auto* message_value =
      MakeGarbageCollected<V8LanguageModelMessageValue>(image_bitmap);
  V8LanguageModelPrompt* input = CreateImagePrompt(message_value);

  ScriptState* script_state = scope.GetScriptState();
  DummyExceptionStateForTesting exception_state;
  ReadableStream* stream = language_model->promptStreaming(
      script_state, input, LanguageModelPromptOptions::Create(),
      exception_state);

  auto* reader =
      stream->GetDefaultReaderForTesting(script_state, ASSERT_NO_EXCEPTION);
  auto read_promise = reader->read(script_state, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(GetRejectedExceptionCode(script_state, read_promise),
            DOMExceptionCode::kSecurityError);
}

TEST_F(LanguageModelTest, PromptResolvesToStringWhenOutputTypesIsTextOnly) {
  V8TestingScope scope;
  auto info = mojom::blink::AILanguageModelInstanceInfo::New();
  info->output_types = Vector<mojom::blink::AILanguageModelPromptType>{
      mojom::blink::AILanguageModelPromptType::kText};
  LanguageModel* language_model =
      CreateLanguageModel(scope.GetExecutionContext(), std::move(info));

  ScriptState* script_state = scope.GetScriptState();
  DummyExceptionStateForTesting exception_state;
  auto promise = language_model->prompt(
      script_state, CreateStringPrompt("Hello"),
      LanguageModelPromptOptions::Create(), exception_state);

  ScriptPromiseTester tester(script_state, promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
  EXPECT_TRUE(tester.Value().V8Value()->IsString());
}

TEST_F(LanguageModelTest,
       PromptResolvesToSequenceWhenOutputTypesIncludesToolCall) {
  V8TestingScope scope;
  ScopedAIPromptAPIToolUseForTest scoped_tool_use(true);
  auto info = mojom::blink::AILanguageModelInstanceInfo::New();
  info->output_types = Vector<mojom::blink::AILanguageModelPromptType>{
      mojom::blink::AILanguageModelPromptType::kText,
      mojom::blink::AILanguageModelPromptType::kToolCall};
  LanguageModel* language_model =
      CreateLanguageModel(scope.GetExecutionContext(), std::move(info));

  ScriptState* script_state = scope.GetScriptState();
  DummyExceptionStateForTesting exception_state;
  auto promise = language_model->prompt(
      script_state, CreateStringPrompt("Hello"),
      LanguageModelPromptOptions::Create(), exception_state);

  ScriptPromiseTester tester(script_state, promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
  EXPECT_TRUE(tester.Value().V8Value()->IsArray());
  auto array = tester.Value().V8Value().As<v8::Array>();
  EXPECT_EQ(array->Length(), 1u);
}

// Tool calls received by a prompt() request that then fails must not be
// returned by a later request on the same session.
TEST_F(LanguageModelTest, PromptDoesNotReturnToolCallsOfFailedRequest) {
  ScopedTestingPlatformSupport<ToolCallTestingPlatform> platform;
  ScopedAIPromptAPIToolUseForTest scoped_tool_use(true);
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  LanguageModel* language_model =
      CreateToolUseLanguageModel(scope.GetExecutionContext());

  auto failed_promise = StartPrompt(script_state, language_model);
  mock_remote_->held_responders_[0]->OnToolCalls(MakeToolCalls("stale_call"));
  mock_remote_->held_responders_[0]->OnError(
      mojom::blink::ModelStreamingResponseStatus::kErrorGenericFailure,
      /*quota_error_info=*/nullptr);
  ScriptPromiseTester failed_tester(script_state, failed_promise);
  failed_tester.WaitUntilSettled();
  EXPECT_TRUE(failed_tester.IsRejected());

  auto promise = StartPrompt(script_state, language_model);
  mock_remote_->held_responders_[1]->OnStreaming("Hello response");
  mock_remote_->held_responders_[1]->OnCompletion(nullptr);
  ScriptPromiseTester tester(script_state, promise);
  tester.WaitUntilSettled();
  ASSERT_TRUE(tester.IsFulfilled());
  EXPECT_EQ(DescribePromptResult(script_state, tester.Value()),
            Vector<String>({"text"}));
}

// Tool calls received by a prompt() request that is then aborted must not be
// returned by a later request on the same session.
TEST_F(LanguageModelTest, PromptDoesNotReturnToolCallsOfAbortedRequest) {
  ScopedTestingPlatformSupport<ToolCallTestingPlatform> platform;
  ScopedAIPromptAPIToolUseForTest scoped_tool_use(true);
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  LanguageModel* language_model =
      CreateToolUseLanguageModel(scope.GetExecutionContext());

  auto* controller = AbortController::Create(script_state);
  auto aborted_promise =
      StartPrompt(script_state, language_model, controller->signal());
  mock_remote_->held_responders_[0]->OnToolCalls(MakeToolCalls("stale_call"));
  // Make sure the tool call is received before the request is aborted.
  mock_remote_->held_responders_[0].FlushForTesting();
  controller->abort(script_state);
  ScriptPromiseTester aborted_tester(script_state, aborted_promise);
  aborted_tester.WaitUntilSettled();
  EXPECT_TRUE(aborted_tester.IsRejected());

  auto promise = StartPrompt(script_state, language_model);
  mock_remote_->held_responders_[1]->OnStreaming("Hello response");
  mock_remote_->held_responders_[1]->OnCompletion(nullptr);
  ScriptPromiseTester tester(script_state, promise);
  tester.WaitUntilSettled();
  ASSERT_TRUE(tester.IsFulfilled());
  EXPECT_EQ(DescribePromptResult(script_state, tester.Value()),
            Vector<String>({"text"}));
}

// Tool calls are only returned by the prompt() request that received them,
// including when requests on the same session overlap.
TEST_F(LanguageModelTest, PromptToolCallsAreScopedToRequest) {
  ScopedTestingPlatformSupport<ToolCallTestingPlatform> platform;
  ScopedAIPromptAPIToolUseForTest scoped_tool_use(true);
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  LanguageModel* language_model =
      CreateToolUseLanguageModel(scope.GetExecutionContext());

  auto first_promise = StartPrompt(script_state, language_model);
  auto second_promise = StartPrompt(script_state, language_model);

  // The first request receives a tool call, then the second request completes
  // while the first is still in progress.
  mock_remote_->held_responders_[0]->OnToolCalls(MakeToolCalls("first_call"));
  mock_remote_->held_responders_[0].FlushForTesting();
  mock_remote_->held_responders_[1]->OnStreaming("Hello response");
  mock_remote_->held_responders_[1]->OnCompletion(nullptr);
  ScriptPromiseTester second_tester(script_state, second_promise);
  second_tester.WaitUntilSettled();
  ASSERT_TRUE(second_tester.IsFulfilled());
  EXPECT_EQ(DescribePromptResult(script_state, second_tester.Value()),
            Vector<String>({"text"}));

  mock_remote_->held_responders_[0]->OnCompletion(nullptr);
  ScriptPromiseTester first_tester(script_state, first_promise);
  first_tester.WaitUntilSettled();
  ASSERT_TRUE(first_tester.IsFulfilled());
  EXPECT_EQ(DescribePromptResult(script_state, first_tester.Value()),
            Vector<String>({"first_call"}));
}

// Sessions without kToolCall in output_types ignore OnToolCalls safely,
// including non-text configurations such as kThought.
TEST_F(LanguageModelTest, PromptIgnoresToolCallsWithoutToolCallOutputType) {
  ScopedTestingPlatformSupport<ToolCallTestingPlatform> platform;
  ScopedAIPromptAPIToolUseForTest scoped_tool_use(true);
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();

  auto info = mojom::blink::AILanguageModelInstanceInfo::New();
  info->output_types = Vector<mojom::blink::AILanguageModelPromptType>{
      mojom::blink::AILanguageModelPromptType::kText,
      mojom::blink::AILanguageModelPromptType::kThought};
  LanguageModel* language_model =
      CreateLanguageModel(scope.GetExecutionContext(), std::move(info));
  mock_remote_->hold_responders_ = true;

  auto promise = StartPrompt(script_state, language_model);
  mock_remote_->held_responders_[0]->OnToolCalls(MakeToolCalls("ignored_call"));
  mock_remote_->held_responders_[0]->OnStreaming("Hello response");
  mock_remote_->held_responders_[0]->OnCompletion(nullptr);
  ScriptPromiseTester tester(script_state, promise);
  tester.WaitUntilSettled();
  ASSERT_TRUE(tester.IsFulfilled());
  EXPECT_EQ(DescribePromptResult(script_state, tester.Value()),
            Vector<String>({"text"}));
}

// Calling destroy() from a JS getter while WebV8ValueConverter::FromV8Value
// converts tool-call arguments or tool-response results must reject cleanly
// without crashing or issuing a Mojo call.
TEST_F(LanguageModelTest, ToolConversionGetterCallsDestroy) {
  ScopedTestingPlatformSupport<TestingPlatformSupport> platform;
  ScopedAIPromptAPIToolUseForTest scoped_tool_use(true);
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();

  enum class InputKind { kToolCall, kToolResponse };
  enum class Method { kPrompt, kPromptStreaming, kAppend, kMeasure };

  auto make_prompt = [&](InputKind kind, base::RepeatingClosure* on_getter) {
    v8::Local<v8::Object> obj = CreateObjectWithGetter(script_state, on_getter);
    HeapVector<Member<LanguageModelMessage>> messages;
    messages.push_back(kind == InputKind::kToolCall
                           ? CreateToolCallMessage(script_state, obj)
                           : CreateToolResponseMessage(script_state, obj));
    return MakeGarbageCollected<V8LanguageModelPrompt>(std::move(messages));
  };

  for (InputKind kind : {InputKind::kToolCall, InputKind::kToolResponse}) {
    for (Method method : {Method::kPrompt, Method::kPromptStreaming,
                          Method::kAppend, Method::kMeasure}) {
      SCOPED_TRACE(testing::Message()
                   << "kind=" << static_cast<int>(kind)
                   << " method=" << static_cast<int>(method));
      auto info = mojom::blink::AILanguageModelInstanceInfo::New();
      info->input_types = Vector<mojom::blink::AILanguageModelPromptType>{
          mojom::blink::AILanguageModelPromptType::kText,
          mojom::blink::AILanguageModelPromptType::kToolCall,
          mojom::blink::AILanguageModelPromptType::kToolResponse};
      info->output_types = Vector<mojom::blink::AILanguageModelPromptType>{
          mojom::blink::AILanguageModelPromptType::kText,
          mojom::blink::AILanguageModelPromptType::kToolCall};
      LanguageModel* language_model =
          CreateLanguageModel(scope.GetExecutionContext(), std::move(info));

      int getter_calls = 0;
      base::RepeatingClosure on_getter = BindRepeating(
          [](LanguageModel* model, ScriptState* state, int* calls) {
            ++(*calls);
            model->destroy(state, ASSERT_NO_EXCEPTION);
          },
          WrapPersistent(language_model), WrapPersistent(script_state),
          Unretained(&getter_calls));
      V8LanguageModelPrompt* input = make_prompt(kind, &on_getter);

      switch (method) {
        case Method::kPrompt: {
          auto promise = language_model->prompt(
              script_state, input, LanguageModelPromptOptions::Create(),
              ASSERT_NO_EXCEPTION);
          EXPECT_EQ(GetRejectedExceptionCode(script_state, promise),
                    DOMExceptionCode::kInvalidStateError);
          break;
        }
        case Method::kPromptStreaming: {
          ReadableStream* stream = language_model->promptStreaming(
              script_state, input, LanguageModelPromptOptions::Create(),
              ASSERT_NO_EXCEPTION);
          auto* reader = stream->GetDefaultReaderForTesting(
              script_state, ASSERT_NO_EXCEPTION);
          auto read_promise = reader->read(script_state, ASSERT_NO_EXCEPTION);
          EXPECT_EQ(GetRejectedExceptionCode(script_state, read_promise),
                    DOMExceptionCode::kInvalidStateError);
          break;
        }
        case Method::kAppend: {
          auto promise = language_model->append(
              script_state, input, LanguageModelAppendOptions::Create(),
              ASSERT_NO_EXCEPTION);
          EXPECT_EQ(GetRejectedExceptionCode(script_state, promise),
                    DOMExceptionCode::kInvalidStateError);
          break;
        }
        case Method::kMeasure: {
          auto promise = language_model->measureContextUsage(
              script_state, input, LanguageModelPromptOptions::Create(),
              ASSERT_NO_EXCEPTION);
          EXPECT_EQ(GetRejectedExceptionCode(script_state, promise),
                    DOMExceptionCode::kInvalidStateError);
          break;
        }
      }

      // Drain async responder disconnect handlers as well.
      test::RunPendingTasks();
      EXPECT_EQ(getter_calls, 1);
      EXPECT_EQ(mock_remote_->call_count_, 0);
    }
  }
}

// Calling abort() from a JS getter while WebV8ValueConverter::FromV8Value
// converts tool-call arguments or tool-response results must reject cleanly
// without crashing, issuing a Mojo call, or converting subsequent entries.
TEST_F(LanguageModelTest, ToolConversionGetterCallsAbort) {
  ScopedTestingPlatformSupport<TestingPlatformSupport> platform;
  ScopedAIPromptAPIToolUseForTest scoped_tool_use(true);
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();

  enum class InputKind { kToolCall, kToolResponse };
  enum class Method { kPrompt, kPromptStreaming, kAppend, kMeasure };

  auto make_message = [&](InputKind kind, base::RepeatingClosure* on_getter) {
    v8::Local<v8::Object> obj = CreateObjectWithGetter(script_state, on_getter);
    return kind == InputKind::kToolCall
               ? CreateToolCallMessage(script_state, obj)
               : CreateToolResponseMessage(script_state, obj);
  };

  for (InputKind kind : {InputKind::kToolCall, InputKind::kToolResponse}) {
    for (Method method : {Method::kPrompt, Method::kPromptStreaming,
                          Method::kAppend, Method::kMeasure}) {
      SCOPED_TRACE(testing::Message()
                   << "kind=" << static_cast<int>(kind)
                   << " method=" << static_cast<int>(method));
      auto info = mojom::blink::AILanguageModelInstanceInfo::New();
      info->input_types = Vector<mojom::blink::AILanguageModelPromptType>{
          mojom::blink::AILanguageModelPromptType::kText,
          mojom::blink::AILanguageModelPromptType::kToolCall,
          mojom::blink::AILanguageModelPromptType::kToolResponse};
      info->output_types = Vector<mojom::blink::AILanguageModelPromptType>{
          mojom::blink::AILanguageModelPromptType::kText,
          mojom::blink::AILanguageModelPromptType::kToolCall};
      LanguageModel* language_model =
          CreateLanguageModel(scope.GetExecutionContext(), std::move(info));

      auto* controller = AbortController::Create(script_state);
      int getter_calls = 0;
      int trailing_getter_calls = 0;
      base::RepeatingClosure on_getter = BindRepeating(
          [](AbortController* abort_controller, ScriptState* state,
             int* calls) {
            ++(*calls);
            abort_controller->abort(state);
          },
          WrapPersistent(controller), WrapPersistent(script_state),
          Unretained(&getter_calls));
      base::RepeatingClosure on_trailing_getter = BindRepeating(
          [](int* calls) { ++(*calls); }, Unretained(&trailing_getter_calls));

      HeapVector<Member<LanguageModelMessage>> messages;
      messages.push_back(make_message(kind, &on_getter));
      messages.push_back(make_message(kind, &on_trailing_getter));
      auto* input =
          MakeGarbageCollected<V8LanguageModelPrompt>(std::move(messages));

      switch (method) {
        case Method::kPrompt: {
          auto* options = LanguageModelPromptOptions::Create();
          options->setSignal(controller->signal());
          auto promise = language_model->prompt(script_state, input, options,
                                                ASSERT_NO_EXCEPTION);
          EXPECT_EQ(GetRejectedExceptionCode(script_state, promise),
                    DOMExceptionCode::kAbortError);
          break;
        }
        case Method::kPromptStreaming: {
          auto* options = LanguageModelPromptOptions::Create();
          options->setSignal(controller->signal());
          ReadableStream* stream = language_model->promptStreaming(
              script_state, input, options, ASSERT_NO_EXCEPTION);
          auto* reader = stream->GetDefaultReaderForTesting(
              script_state, ASSERT_NO_EXCEPTION);
          auto read_promise = reader->read(script_state, ASSERT_NO_EXCEPTION);
          EXPECT_EQ(GetRejectedExceptionCode(script_state, read_promise),
                    DOMExceptionCode::kAbortError);
          break;
        }
        case Method::kAppend: {
          auto* options = LanguageModelAppendOptions::Create();
          options->setSignal(controller->signal());
          auto promise = language_model->append(script_state, input, options,
                                                ASSERT_NO_EXCEPTION);
          EXPECT_EQ(GetRejectedExceptionCode(script_state, promise),
                    DOMExceptionCode::kAbortError);
          break;
        }
        case Method::kMeasure: {
          auto* options = LanguageModelPromptOptions::Create();
          options->setSignal(controller->signal());
          auto promise = language_model->measureContextUsage(
              script_state, input, options, ASSERT_NO_EXCEPTION);
          EXPECT_EQ(GetRejectedExceptionCode(script_state, promise),
                    DOMExceptionCode::kAbortError);
          break;
        }
      }

      test::RunPendingTasks();
      EXPECT_EQ(getter_calls, 1);
      EXPECT_EQ(trailing_getter_calls, 0);
      EXPECT_EQ(mock_remote_->call_count_, 0);
    }
  }
}

// Calling abort() from a tool `inputSchema` getter during LanguageModel.create
// clears the resolver synchronously; subsequent error paths must not
// dereference it or send CreateLanguageModel().
TEST_F(LanguageModelTest, CreateToolSchemaGetterCallsAbort) {
  ScopedTestingPlatformSupport<TestingPlatformSupport> platform;
  ScopedAIPromptAPIForTest scoped_prompt_api(true);
  ScopedAIPromptAPIToolUseForTest scoped_tool_use(true);
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  v8::Isolate* isolate = scope.GetIsolate();
  v8::Local<v8::Context> context = scope.GetContext();

  MockAIManager mock_ai_manager;
  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::AIManager::Name_,
      BindRepeating(&MockAIManager::Bind, Unretained(&mock_ai_manager)));

  auto make_options = [&](AbortController* controller,
                          v8::Local<v8::Object> schema,
                          bool with_invalid_initial_prompt) {
    auto* expected_output = LanguageModelExpected::Create();
    expected_output->setType(V8LanguageModelMessageType(
        V8LanguageModelMessageType::Enum::kToolCall));
    HeapVector<Member<LanguageModelExpected>> expected_outputs;
    expected_outputs.push_back(expected_output);

    auto* tool = LanguageModelToolDeclaration::Create();
    tool->setName("lookup");
    tool->setDescription("desc");
    tool->setInputSchema(ScriptObject(isolate, schema));
    HeapVector<Member<LanguageModelToolDeclaration>> tools;
    tools.push_back(tool);

    auto* options = LanguageModelCreateOptions::Create();
    options->setSignal(controller->signal());
    options->setExpectedOutputs(std::move(expected_outputs));
    options->setTools(std::move(tools));
    if (with_invalid_initial_prompt) {
      auto* message = MakeGarbageCollected<LanguageModelMessage>();
      message->setRole(V8LanguageModelMessageRole(
          V8LanguageModelMessageRole::Enum::kAssistant));
      message->setContent(
          MakeGarbageCollected<
              V8UnionLanguageModelMessageContentSequenceOrString>("hi"));
      message->setPrefix(true);
      HeapVector<Member<LanguageModelMessage>> initial_prompts;
      initial_prompts.push_back(message);
      options->setInitialPrompts(std::move(initial_prompts));
    }
    return options;
  };

  // 1. Getter calls abort() and throws.
  {
    auto* controller = AbortController::Create(script_state);
    int getter_calls = 0;
    base::RepeatingClosure on_getter = BindRepeating(
        [](AbortController* abort_controller, ScriptState* state, int* calls) {
          ++(*calls);
          abort_controller->abort(state);
          state->GetIsolate()->ThrowError("boom");
        },
        WrapPersistent(controller), WrapPersistent(script_state),
        Unretained(&getter_calls));
    v8::Local<v8::Function> getter =
        v8::FunctionTemplate::New(
            isolate,
            [](const v8::FunctionCallbackInfo<v8::Value>& info) {
              static_cast<base::RepeatingClosure*>(
                  info.Data().As<v8::External>()->Value(
                      v8::kExternalPointerTypeTagDefault))
                  ->Run();
            },
            v8::External::New(isolate, &on_getter,
                              v8::kExternalPointerTypeTagDefault))
            ->GetFunction(context)
            .ToLocalChecked();
    v8::Local<v8::Object> schema = v8::Object::New(isolate);
    schema->SetAccessorProperty(V8String(isolate, "type"), getter, {},
                                v8::None);

    auto promise = LanguageModel::create(
        script_state,
        make_options(controller, schema, /*with_invalid_initial_prompt=*/false),
        ASSERT_NO_EXCEPTION);
    EXPECT_EQ(GetRejectedExceptionCode(script_state, promise),
              DOMExceptionCode::kAbortError);
    EXPECT_EQ(getter_calls, 1);
    EXPECT_FALSE(mock_ai_manager.last_create_options_);
  }

  // 2. Getter calls abort() and returns an invalid schema type ("ok").
  {
    auto* controller = AbortController::Create(script_state);
    int getter_calls = 0;
    base::RepeatingClosure on_getter = BindRepeating(
        [](AbortController* abort_controller, ScriptState* state, int* calls) {
          ++(*calls);
          abort_controller->abort(state);
        },
        WrapPersistent(controller), WrapPersistent(script_state),
        Unretained(&getter_calls));
    v8::Local<v8::Function> getter =
        v8::FunctionTemplate::New(
            isolate,
            [](const v8::FunctionCallbackInfo<v8::Value>& info) {
              static_cast<base::RepeatingClosure*>(
                  info.Data().As<v8::External>()->Value(
                      v8::kExternalPointerTypeTagDefault))
                  ->Run();
              info.GetReturnValue().Set(V8String(info.GetIsolate(), "ok"));
            },
            v8::External::New(isolate, &on_getter,
                              v8::kExternalPointerTypeTagDefault))
            ->GetFunction(context)
            .ToLocalChecked();
    v8::Local<v8::Object> schema = v8::Object::New(isolate);
    schema->SetAccessorProperty(V8String(isolate, "type"), getter, {},
                                v8::None);

    auto promise = LanguageModel::create(
        script_state,
        make_options(controller, schema, /*with_invalid_initial_prompt=*/false),
        ASSERT_NO_EXCEPTION);
    EXPECT_EQ(GetRejectedExceptionCode(script_state, promise),
              DOMExceptionCode::kAbortError);
    EXPECT_EQ(getter_calls, 1);
    EXPECT_FALSE(mock_ai_manager.last_create_options_);
  }

  // 3. Getter succeeds in JSON::Stringify, then calls abort() in
  // WebV8ValueConverter::FromV8Value with an invalid initialPrompts entry.
  {
    auto* controller = AbortController::Create(script_state);
    int getter_calls = 0;
    base::RepeatingClosure on_getter = BindRepeating(
        [](AbortController* abort_controller, ScriptState* state, int* calls) {
          if (++(*calls) == 2) {
            abort_controller->abort(state);
          }
        },
        WrapPersistent(controller), WrapPersistent(script_state),
        Unretained(&getter_calls));
    v8::Local<v8::Object> schema =
        CreateObjectWithGetter(script_state, &on_getter);
    ASSERT_TRUE(schema
                    ->Set(context, V8String(isolate, "type"),
                          V8String(isolate, "object"))
                    .FromJust());

    auto promise = LanguageModel::create(
        script_state,
        make_options(controller, schema, /*with_invalid_initial_prompt=*/true),
        ASSERT_NO_EXCEPTION);
    EXPECT_EQ(GetRejectedExceptionCode(script_state, promise),
              DOMExceptionCode::kAbortError);
    EXPECT_EQ(getter_calls, 2);
    EXPECT_FALSE(mock_ai_manager.last_create_options_);
  }

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::AIManager::Name_, {});
}

// Calling destroy() or abort() from a `responseConstraint` getter during
// JSON.stringify() must reject/throw cleanly without hitting
// CHECK(!abort_signal_->aborted()) or issuing a Mojo call.
TEST_F(LanguageModelTest, ResponseConstraintGetterCallsDestroyOrAbort) {
  ScopedAIPromptAPIStructuredOutputForTest scoped_structured_output(true);
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  v8::Isolate* isolate = scope.GetIsolate();

  enum class Action { kDestroy, kAbort };
  enum class Method { kPrompt, kPromptStreaming, kMeasure };

  for (Action action : {Action::kDestroy, Action::kAbort}) {
    for (Method method :
         {Method::kPrompt, Method::kPromptStreaming, Method::kMeasure}) {
      SCOPED_TRACE(testing::Message()
                   << "action=" << static_cast<int>(action)
                   << " method=" << static_cast<int>(method));
      LanguageModel* language_model =
          CreateLanguageModel(scope.GetExecutionContext());
      auto* controller = AbortController::Create(script_state);
      int getter_calls = 0;
      base::RepeatingClosure on_getter = BindRepeating(
          [](Action act, LanguageModel* model, AbortController* abort_ctrl,
             ScriptState* state, int* calls) {
            ++(*calls);
            if (act == Action::kDestroy) {
              model->destroy(state, ASSERT_NO_EXCEPTION);
            } else {
              abort_ctrl->abort(state);
            }
          },
          action, WrapPersistent(language_model), WrapPersistent(controller),
          WrapPersistent(script_state), Unretained(&getter_calls));

      v8::Local<v8::Object> schema =
          CreateObjectWithGetter(script_state, &on_getter);
      auto* options = LanguageModelPromptOptions::Create();
      options->setSignal(controller->signal());
      options->setResponseConstraint(ScriptObject(isolate, schema));

      v8::TryCatch try_catch(isolate);
      {
        ExceptionState exception_state(isolate);
        switch (method) {
          case Method::kPrompt:
            EXPECT_TRUE(language_model
                            ->prompt(script_state, CreateStringPrompt("Hello"),
                                     options, exception_state)
                            .IsEmpty());
            break;
          case Method::kPromptStreaming:
            EXPECT_EQ(language_model->promptStreaming(
                          script_state, CreateStringPrompt("Hello"), options,
                          exception_state),
                      nullptr);
            break;
          case Method::kMeasure:
            EXPECT_TRUE(language_model
                            ->measureContextUsage(script_state,
                                                  CreateStringPrompt("Hello"),
                                                  options, exception_state)
                            .IsEmpty());
            break;
        }
      }
      ASSERT_TRUE(try_catch.HasCaught());
      auto* dom_exception =
          V8DOMException::ToWrappable(isolate, try_catch.Exception());
      ASSERT_TRUE(dom_exception);
      EXPECT_EQ(static_cast<DOMExceptionCode>(dom_exception->code()),
                action == Action::kDestroy
                    ? DOMExceptionCode::kInvalidStateError
                    : DOMExceptionCode::kAbortError);
      try_catch.Reset();

      test::RunPendingTasks();
      EXPECT_EQ(getter_calls, 1);
      EXPECT_EQ(mock_remote_->call_count_, 0);
    }
  }
}

// A tool `inputSchema` whose V8 value converts to a non-dict base::Value (e.g.
// a JS Array with `type = "object"`) must reject with TypeError instead of
// crashing in base::Value::TakeDict().
TEST_F(LanguageModelTest, CreateRejectsNonDictToolInputSchema) {
  class ListV8ValueConverter : public WebV8ValueConverter {
   public:
    void SetDateAllowed(bool val) override {}
    void SetRegExpAllowed(bool val) override {}
    v8::Local<v8::Value> ToV8Value(base::ValueView value,
                                   v8::Local<v8::Context> context) override {
      return v8::Local<v8::Value>();
    }
    std::unique_ptr<base::Value> FromV8Value(
        v8::Local<v8::Value> value,
        v8::Local<v8::Context> context) override {
      return std::make_unique<base::Value>(base::ListValue());
    }
  };
  class ListSchemaTestingPlatform : public TestingPlatformSupport {
   public:
    std::unique_ptr<WebV8ValueConverter> CreateWebV8ValueConverter() override {
      return std::make_unique<ListV8ValueConverter>();
    }
  };

  ScopedTestingPlatformSupport<ListSchemaTestingPlatform> platform;
  ScopedAIPromptAPIForTest scoped_prompt_api(true);
  ScopedAIPromptAPIToolUseForTest scoped_tool_use(true);
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  v8::Isolate* isolate = scope.GetIsolate();
  v8::Local<v8::Context> context = scope.GetContext();

  MockAIManager mock_ai_manager;
  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::AIManager::Name_,
      BindRepeating(&MockAIManager::Bind, Unretained(&mock_ai_manager)));

  v8::Local<v8::Array> array_schema = v8::Array::New(isolate);
  ASSERT_TRUE(
      array_schema
          ->Set(context, V8String(isolate, "type"), V8String(isolate, "object"))
          .FromJust());

  auto* expected_output = LanguageModelExpected::Create();
  expected_output->setType(
      V8LanguageModelMessageType(V8LanguageModelMessageType::Enum::kToolCall));
  HeapVector<Member<LanguageModelExpected>> expected_outputs;
  expected_outputs.push_back(expected_output);

  auto* tool = LanguageModelToolDeclaration::Create();
  tool->setName("lookup");
  tool->setDescription("desc");
  tool->setInputSchema(ScriptObject(isolate, array_schema));
  HeapVector<Member<LanguageModelToolDeclaration>> tools;
  tools.push_back(tool);

  auto* options = LanguageModelCreateOptions::Create();
  options->setExpectedOutputs(std::move(expected_outputs));
  options->setTools(std::move(tools));

  auto promise =
      LanguageModel::create(script_state, options, ASSERT_NO_EXCEPTION);
  ScriptPromiseTester tester(script_state, promise);
  tester.WaitUntilSettled();
  ASSERT_TRUE(tester.IsRejected());
  EXPECT_TRUE(tester.ValueAsString().starts_with("TypeError:"));
  EXPECT_FALSE(mock_ai_manager.last_create_options_);

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::AIManager::Name_, {});
}

TEST_F(LanguageModelTest, SamplingModeTakesPrecedenceOverLegacyParams) {
  ScopedAIPromptAPIForTest scoped_prompt_api(true);
  ScopedAIPromptAPIParamsForTest scoped_params(true);
  ScopedAIPromptAPILegacyParamsForTest scoped_legacy_params(true);
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();

  MockAIManager mock_ai_manager;
  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::AIManager::Name_,
      BindRepeating(&MockAIManager::Bind, Unretained(&mock_ai_manager)));

  auto check_create =
      [&](LanguageModelCreateOptions* options,
          mojom::blink::AILanguageModelSamplingMode expected_mojo_mode) {
        DummyExceptionStateForTesting exception_state;
        auto promise =
            LanguageModel::create(script_state, options, exception_state);
        ASSERT_FALSE(exception_state.HadException());

        ScriptPromiseTester tester(script_state, promise);
        tester.WaitUntilSettled();
        ASSERT_TRUE(tester.IsFulfilled());

        LanguageModel* model = V8LanguageModel::ToWrappable(
            scope.GetIsolate(), tester.Value().V8Value());
        ASSERT_TRUE(model);
        EXPECT_EQ(model->samplingMode(), options->samplingMode());
        EXPECT_NE(model->temperature(), 0.8f);
        EXPECT_NE(model->topK(), 10u);

        ASSERT_TRUE(mock_ai_manager.last_can_create_options_);
        EXPECT_EQ(mock_ai_manager.last_can_create_options_->sampling_mode,
                  expected_mojo_mode);
        EXPECT_FALSE(mock_ai_manager.last_can_create_options_->sampling_params);

        ASSERT_TRUE(mock_ai_manager.last_create_options_);
        EXPECT_EQ(mock_ai_manager.last_create_options_->sampling_mode,
                  expected_mojo_mode);
        EXPECT_FALSE(mock_ai_manager.last_create_options_->sampling_params);
      };

  {
    auto* options = LanguageModelCreateOptions::Create();
    options->setSamplingMode(
        V8LanguageModelSamplingMode::Enum::kMostPredictable);
    options->setTemperature(0.8);
    check_create(options,
                 mojom::blink::AILanguageModelSamplingMode::kMostPredictable);
  }

  {
    auto* options = LanguageModelCreateOptions::Create();
    options->setSamplingMode(V8LanguageModelSamplingMode::Enum::kPredictable);
    options->setTopK(10);
    check_create(options,
                 mojom::blink::AILanguageModelSamplingMode::kPredictable);
  }

  {
    auto* options = LanguageModelCreateOptions::Create();
    options->setSamplingMode(V8LanguageModelSamplingMode::Enum::kCreative);
    options->setTemperature(0.8);
    options->setTopK(10);
    check_create(options, mojom::blink::AILanguageModelSamplingMode::kCreative);
  }

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::AIManager::Name_, {});
}

TEST_F(LanguageModelTest, MeasureContextUsageResponseConstraint) {
  ScopedAIPromptAPIStructuredOutputForTest scoped_structured_output(true);
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  v8::Isolate* isolate = scope.GetIsolate();
  v8::Local<v8::Context> context = scope.GetContext();
  LanguageModel* language_model =
      CreateLanguageModel(scope.GetExecutionContext());

  v8::Local<v8::Object> schema_obj =
      v8::JSON::Parse(context, V8String(isolate, R"({"type":"string"})"))
          .ToLocalChecked()
          .As<v8::Object>();

  // JSON schema constraint appends schema instructions by default.
  {
    auto* options = LanguageModelPromptOptions::Create();
    options->setResponseConstraint(ScriptObject(isolate, schema_obj));
    DummyExceptionStateForTesting exception_state;
    auto promise = language_model->measureContextUsage(
        script_state, CreateStringPrompt("Hello"), options, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    ScriptPromiseTester tester(script_state, promise);
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsFulfilled());
    EXPECT_EQ(mock_remote_->call_count_, 1);
    ASSERT_EQ(mock_remote_->last_prompts_.size(), 1u);
    EXPECT_EQ(mock_remote_->last_prompts_[0]->role,
              mojom::blink::AILanguageModelPromptRole::kUser);
    ASSERT_EQ(mock_remote_->last_prompts_[0]->content.size(), 2u);
    EXPECT_EQ(mock_remote_->last_prompts_[0]->content[0]->get_text(), "Hello");
    EXPECT_EQ(mock_remote_->last_prompts_[0]->content[1]->get_text(),
              "\n\nRemember to respond in JSON that follows this \"JSON "
              "Schema\" specification:\n{\"type\":\"string\"}");
  }

  // omitResponseConstraintInput: true omits schema instructions.
  {
    mock_remote_->last_prompts_.clear();
    auto* options = LanguageModelPromptOptions::Create();
    options->setResponseConstraint(ScriptObject(isolate, schema_obj));
    options->setOmitResponseConstraintInput(true);
    DummyExceptionStateForTesting exception_state;
    auto promise = language_model->measureContextUsage(
        script_state, CreateStringPrompt("Hello"), options, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    ScriptPromiseTester tester(script_state, promise);
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsFulfilled());
    EXPECT_EQ(mock_remote_->call_count_, 2);
    ASSERT_EQ(mock_remote_->last_prompts_.size(), 1u);
    ASSERT_EQ(mock_remote_->last_prompts_[0]->content.size(), 1u);
    EXPECT_EQ(mock_remote_->last_prompts_[0]->content[0]->get_text(), "Hello");
  }

  // RegExp constraint does not append schema instructions.
  {
    mock_remote_->last_prompts_.clear();
    v8::Local<v8::RegExp> regex_obj =
        v8::RegExp::New(context, V8String(isolate, "[a-z]+"), v8::RegExp::kNone)
            .ToLocalChecked();
    auto* options = LanguageModelPromptOptions::Create();
    options->setResponseConstraint(ScriptObject(isolate, regex_obj));
    DummyExceptionStateForTesting exception_state;
    auto promise = language_model->measureContextUsage(
        script_state, CreateStringPrompt("Hello"), options, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    ScriptPromiseTester tester(script_state, promise);
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsFulfilled());
    EXPECT_EQ(mock_remote_->call_count_, 3);
    ASSERT_EQ(mock_remote_->last_prompts_.size(), 1u);
    ASSERT_EQ(mock_remote_->last_prompts_[0]->content.size(), 1u);
    EXPECT_EQ(mock_remote_->last_prompts_[0]->content[0]->get_text(), "Hello");
  }

  // Circular reference in responseConstraint throws NotSupportedError.
  {
    v8::Local<v8::Object> circular_obj = v8::Object::New(isolate);
    ASSERT_TRUE(
        circular_obj->Set(context, V8String(isolate, "self"), circular_obj)
            .FromJust());
    auto* options = LanguageModelPromptOptions::Create();
    options->setResponseConstraint(ScriptObject(isolate, circular_obj));
    DummyExceptionStateForTesting exception_state;
    language_model->measureContextUsage(
        script_state, CreateStringPrompt("Hello"), options, exception_state);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kNotSupportedError);
    EXPECT_EQ(mock_remote_->call_count_, 3);
  }
}

TEST_F(LanguageModelTest, ThinkingEffortDefaultsToNoneWhenUnset) {
  V8TestingScope scope;
  ScopedAIPromptAPIThinkingModeForTest scoped_thinking(true);
  LanguageModel* language_model =
      CreateLanguageModel(scope.GetExecutionContext());

  EXPECT_EQ(language_model->thinkingEffort(),
            V8LanguageModelThinkingEffort::Enum::kNone);
}

TEST_F(LanguageModelTest, PromptAndStreamingSendThinkingEffortOverride) {
  V8TestingScope scope;
  ScopedAIPromptAPIThinkingModeForTest scoped_thinking(true);
  auto info = mojom::blink::AILanguageModelInstanceInfo::New();
  info->thinking_effort = mojom::blink::AILanguageModelThinkingEffort::kMedium;
  LanguageModel* language_model =
      CreateLanguageModel(scope.GetExecutionContext(), std::move(info));
  EXPECT_EQ(language_model->thinkingEffort(),
            V8LanguageModelThinkingEffort::Enum::kMedium);

  // Per prompt override is sent for that turn only without changing session
  // `thinkingEffort`.
  auto* prompt_options = LanguageModelPromptOptions::Create();
  prompt_options->setThinkingEffort(V8LanguageModelThinkingEffort(
      V8LanguageModelThinkingEffort::Enum::kHigh));
  DummyExceptionStateForTesting exception_state;
  language_model->prompt(scope.GetScriptState(), CreateStringPrompt("hi"),
                         prompt_options, exception_state);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return mock_remote_->call_count_ == 1; }));
  EXPECT_EQ(mock_remote_->last_thinking_effort_,
            mojom::blink::AILanguageModelThinkingEffort::kHigh);
  EXPECT_EQ(language_model->thinkingEffort(),
            V8LanguageModelThinkingEffort::Enum::kMedium);

  auto* stream_options = LanguageModelPromptOptions::Create();
  stream_options->setThinkingEffort(
      V8LanguageModelThinkingEffort(V8LanguageModelThinkingEffort::Enum::kLow));
  language_model->promptStreaming(scope.GetScriptState(),
                                  CreateStringPrompt("hi"), stream_options,
                                  exception_state);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return mock_remote_->call_count_ == 2; }));
  EXPECT_EQ(mock_remote_->last_thinking_effort_,
            mojom::blink::AILanguageModelThinkingEffort::kLow);

  // Without an override, no effort is sent and the session effort applies.
  language_model->prompt(scope.GetScriptState(), CreateStringPrompt("hi"),
                         LanguageModelPromptOptions::Create(), exception_state);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return mock_remote_->call_count_ == 3; }));
  EXPECT_FALSE(mock_remote_->last_thinking_effort_.has_value());
}

TEST_F(LanguageModelTest, NonThinkingSessionRejectsEnablingThinking) {
  V8TestingScope scope;
  ScopedAIPromptAPIThinkingModeForTest scoped_thinking(true);
  LanguageModel* session = CreateLanguageModel(scope.GetExecutionContext());
  ASSERT_FALSE(session->has_context());

  auto* low_options =
      CreatePromptOptions(V8LanguageModelThinkingEffort::Enum::kLow);
  base::HistogramTester histograms;
  ExpectPromptAndStreamingReject(scope.GetScriptState(), session, low_options,
                                 DOMExceptionCode::kNotSupportedError);
  histograms.ExpectTotalCount(AIMetrics::GetAISessionResponseStatusMetricName(
                                  AIMetrics::AISessionType::kLanguageModel),
                              0);
  EXPECT_FALSE(session->has_context());
  EXPECT_EQ(mock_remote_->call_count_, 0);

  // Aborted signal takes precedence over NotSupportedError.
  auto* abort_controller = AbortController::Create(scope.GetScriptState());
  abort_controller->abort(scope.GetScriptState());
  auto* aborted_low_options = CreatePromptOptions(
      V8LanguageModelThinkingEffort::Enum::kLow, abort_controller->signal());
  auto expect_aborted = [&](auto&& invoke) {
    v8::TryCatch try_catch(scope.GetIsolate());
    DummyExceptionStateForTesting exception_state;
    invoke(exception_state);
    ASSERT_TRUE(try_catch.HasCaught());
    EXPECT_FALSE(exception_state.HadException());
    auto* dom_exception =
        V8DOMException::ToWrappable(scope.GetIsolate(), try_catch.Exception());
    ASSERT_TRUE(dom_exception);
    EXPECT_EQ(static_cast<DOMExceptionCode>(dom_exception->code()),
              DOMExceptionCode::kAbortError);
  };
  expect_aborted([&](ExceptionState& state) {
    EXPECT_TRUE(session
                    ->prompt(scope.GetScriptState(), CreateStringPrompt("hi"),
                             aborted_low_options, state)
                    .IsEmpty());
  });
  expect_aborted([&](ExceptionState& state) {
    EXPECT_EQ(session->promptStreaming(scope.GetScriptState(),
                                       CreateStringPrompt("hi"),
                                       aborted_low_options, state),
              nullptr);
  });

  // Explicit "none" matches the session and succeeds.
  ScriptPromiseTester none_tester(
      scope.GetScriptState(),
      session->prompt(
          scope.GetScriptState(), CreateStringPrompt("hi"),
          CreatePromptOptions(V8LanguageModelThinkingEffort::Enum::kNone),
          ASSERT_NO_EXCEPTION));
  none_tester.WaitUntilSettled();
  EXPECT_TRUE(none_tester.IsFulfilled());
  EXPECT_EQ(mock_remote_->call_count_, 1);
  EXPECT_EQ(mock_remote_->last_thinking_effort_,
            mojom::blink::AILanguageModelThinkingEffort::kNone);
  EXPECT_TRUE(session->has_context());

  // Destroyed session takes precedence over NotSupportedError.
  session->destroy(scope.GetScriptState(), ASSERT_NO_EXCEPTION);
  ExpectPromptAndStreamingThrow(scope.GetScriptState(), session, low_options,
                                DOMExceptionCode::kInvalidStateError);
}

TEST_F(LanguageModelTest, ThinkingSessionRejectsDisablingThinking) {
  V8TestingScope scope;
  ScopedAIPromptAPIThinkingModeForTest scoped_thinking(true);
  LanguageModel* session = CreateThinkingLanguageModel(
      scope.GetExecutionContext(),
      mojom::blink::AILanguageModelThinkingEffort::kMedium);

  auto* none_options =
      CreatePromptOptions(V8LanguageModelThinkingEffort::Enum::kNone);
  ExpectPromptAndStreamingReject(scope.GetScriptState(), session, none_options,
                                 DOMExceptionCode::kNotSupportedError);
  EXPECT_FALSE(session->has_context());
  EXPECT_EQ(mock_remote_->call_count_, 0);

  // measureContextUsage() ignores thinkingEffort.
  ScriptPromiseTester usage_tester(
      scope.GetScriptState(),
      session->measureContextUsage(scope.GetScriptState(),
                                   CreateStringPrompt("hi"), none_options,
                                   ASSERT_NO_EXCEPTION));
  usage_tester.WaitUntilSettled();
  EXPECT_TRUE(usage_tester.IsFulfilled());
  EXPECT_EQ(mock_remote_->call_count_, 1);
}

TEST_F(LanguageModelTest, CreateAvailabilityAndClonePreserveThinkingEffort) {
  ScopedAIPromptAPIForTest scoped_prompt_api(true);
  ScopedAIPromptAPIThinkingModeForTest scoped_thinking(true);
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  MockAIManager mock_ai_manager;
  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::AIManager::Name_,
      BindRepeating(&MockAIManager::Bind, Unretained(&mock_ai_manager)));

  auto* avail_options = LanguageModelCreateCoreOptions::Create();
  avail_options->setThinkingEffort(
      V8LanguageModelThinkingEffort(V8LanguageModelThinkingEffort::Enum::kLow));
  DummyExceptionStateForTesting exception_state;
  ScriptPromiseTester avail_tester(
      script_state, LanguageModel::availability(script_state, avail_options,
                                                exception_state));
  avail_tester.WaitUntilSettled();
  ASSERT_TRUE(avail_tester.IsFulfilled());
  EXPECT_EQ(avail_tester.ValueAsString(), "available");
  ASSERT_TRUE(mock_ai_manager.last_can_create_options_);
  EXPECT_EQ(mock_ai_manager.last_can_create_options_->thinking_effort,
            mojom::blink::AILanguageModelThinkingEffort::kLow);

  auto* create_options = LanguageModelCreateOptions::Create();
  create_options->setThinkingEffort(V8LanguageModelThinkingEffort(
      V8LanguageModelThinkingEffort::Enum::kHigh));
  auto* expected_output = LanguageModelExpected::Create();
  expected_output->setType(V8LanguageModelMessageType::Enum::kThought);
  create_options->setExpectedOutputs({expected_output});
  ScriptPromiseTester create_tester(
      script_state,
      LanguageModel::create(script_state, create_options, exception_state));
  create_tester.WaitUntilSettled();
  ASSERT_TRUE(create_tester.IsFulfilled());
  ASSERT_TRUE(mock_ai_manager.last_create_options_);
  EXPECT_EQ(mock_ai_manager.last_create_options_->thinking_effort,
            mojom::blink::AILanguageModelThinkingEffort::kHigh);
  ASSERT_TRUE(mock_ai_manager.last_create_options_->expected_outputs);
  ASSERT_EQ(mock_ai_manager.last_create_options_->expected_outputs->size(), 1u);
  EXPECT_EQ(mock_ai_manager.last_create_options_->expected_outputs->at(0)->type,
            mojom::blink::AILanguageModelPromptType::kThought);
  LanguageModel* session = V8LanguageModel::ToWrappable(
      scope.GetIsolate(), create_tester.Value().V8Value());
  ASSERT_TRUE(session);
  EXPECT_EQ(session->thinkingEffort(),
            V8LanguageModelThinkingEffort::Enum::kHigh);

  mock_ai_manager.mock_language_model_->fork_info_ =
      mojom::blink::AILanguageModelInstanceInfo::New();
  mock_ai_manager.mock_language_model_->fork_info_->sampling_params =
      mojom::blink::AILanguageModelSamplingParams::New(3, 1.0f);
  ScriptPromiseTester clone_tester(
      script_state,
      session->clone(script_state, LanguageModelCloneOptions::Create(),
                     exception_state));
  clone_tester.WaitUntilSettled();
  ASSERT_TRUE(clone_tester.IsFulfilled());
  LanguageModel* clone = V8LanguageModel::ToWrappable(
      scope.GetIsolate(), clone_tester.Value().V8Value());
  ASSERT_TRUE(clone);
  EXPECT_EQ(clone->thinkingEffort(),
            V8LanguageModelThinkingEffort::Enum::kHigh);
  ExpectPromptAndStreamingReject(
      script_state, clone,
      CreatePromptOptions(V8LanguageModelThinkingEffort::Enum::kNone),
      DOMExceptionCode::kNotSupportedError);

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::AIManager::Name_, {});
}

TEST_F(LanguageModelTest, RejectsExpectedThoughtsWhenThinkingModeDisabled) {
  ScopedAIPromptAPIForTest scoped_prompt_api(true);
  ScopedAIPromptAPIThinkingModeForTest scoped_thinking(false);
  V8TestingScope scope;
  auto* expected_output = LanguageModelExpected::Create();
  expected_output->setType(V8LanguageModelMessageType::Enum::kThought);
  auto* options = LanguageModelCreateOptions::Create();
  options->setThinkingEffort(V8LanguageModelThinkingEffort::Enum::kLow);
  options->setExpectedOutputs({expected_output});

  DummyExceptionStateForTesting create_exception;
  LanguageModel::create(scope.GetScriptState(), options, create_exception);
  EXPECT_EQ(create_exception.CodeAs<ESErrorType>(), ESErrorType::kTypeError);
  DummyExceptionStateForTesting availability_exception;
  LanguageModel::availability(scope.GetScriptState(), options,
                              availability_exception);
  EXPECT_EQ(availability_exception.CodeAs<ESErrorType>(),
            ESErrorType::kTypeError);
}

TEST_F(LanguageModelTest, WarnsOnceWhenThinkingUsesNonBalancedSampling) {
  ScopedAIPromptAPIForTest scoped_prompt_api(true);
  ScopedAIPromptAPIParamsForTest scoped_params(true);
  ScopedAIPromptAPIThinkingModeForTest scoped_thinking(true);
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  MockAIManager mock_ai_manager;
  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::AIManager::Name_,
      BindRepeating(&MockAIManager::Bind, Unretained(&mock_ai_manager)));
  auto& console_messages = scope.GetPage().GetConsoleMessageStorage();
  auto count_thinking_warnings = [&]() {
    size_t count = 0;
    for (wtf_size_t i = 0; i < console_messages.size(); ++i) {
      const ConsoleMessage* msg = console_messages.at(i);
      if (msg->GetLevel() == mojom::blink::ConsoleMessageLevel::kWarning &&
          msg->Message() ==
              "Thinking mode works best with the default (\"balanced\") "
              "sampling configuration. Using custom sampling options may "
              "degrade reasoning quality.") {
        ++count;
      }
    }
    return count;
  };

  auto create_session = [&](LanguageModelCreateOptions* options) {
    DummyExceptionStateForTesting exception_state;
    ScriptPromiseTester tester(
        script_state,
        LanguageModel::create(script_state, options, exception_state));
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsFulfilled());
    return V8LanguageModel::ToWrappable(scope.GetIsolate(),
                                        tester.Value().V8Value());
  };

  // Default creation uses `"balanced"` sampling even when `AIPromptAPIParams`
  // is disabled, so thinking does not warn.
  {
    ScopedAIPromptAPIParamsForTest disabled_params(false);
    auto* options = LanguageModelCreateOptions::Create();
    options->setThinkingEffort(V8LanguageModelThinkingEffort(
        V8LanguageModelThinkingEffort::Enum::kHigh));
    LanguageModel* session = create_session(options);
    ASSERT_TRUE(session);
    ASSERT_TRUE(mock_ai_manager.last_create_options_);
    EXPECT_EQ(mock_ai_manager.last_create_options_->sampling_mode,
              mojom::blink::AILanguageModelSamplingMode::kBalanced);
    EXPECT_EQ(count_thinking_warnings(), 0u);
  }

  // Creating with thinking enabled on a non `"balanced"` session warns once at
  // `create()`, and neither subsequent prompts nor `clone()` repeat it.
  {
    auto* options = LanguageModelCreateOptions::Create();
    options->setSamplingMode(V8LanguageModelSamplingMode::Enum::kCreative);
    options->setThinkingEffort(V8LanguageModelThinkingEffort(
        V8LanguageModelThinkingEffort::Enum::kMedium));
    LanguageModel* session = create_session(options);
    ASSERT_TRUE(session);
    EXPECT_EQ(count_thinking_warnings(), 1u);

    DummyExceptionStateForTesting exception_state;
    ScriptPromiseTester prompt_tester(
        script_state,
        session->prompt(script_state, CreateStringPrompt("hi"),
                        LanguageModelPromptOptions::Create(), exception_state));
    prompt_tester.WaitUntilSettled();
    EXPECT_EQ(count_thinking_warnings(), 1u);

    mock_ai_manager.mock_language_model_->fork_info_ =
        mojom::blink::AILanguageModelInstanceInfo::New();
    mock_ai_manager.mock_language_model_->fork_info_->sampling_params =
        mojom::blink::AILanguageModelSamplingParams::New(3, 1.0f);
    ScriptPromiseTester clone_tester(
        script_state,
        session->clone(script_state, LanguageModelCloneOptions::Create(),
                       exception_state));
    clone_tester.WaitUntilSettled();
    ASSERT_TRUE(clone_tester.IsFulfilled());
    LanguageModel* clone = V8LanguageModel::ToWrappable(
        scope.GetIsolate(), clone_tester.Value().V8Value());
    ASSERT_TRUE(clone);
    ScriptPromiseTester clone_prompt_tester(
        script_state,
        clone->prompt(script_state, CreateStringPrompt("hi"),
                      LanguageModelPromptOptions::Create(), exception_state));
    clone_prompt_tester.WaitUntilSettled();
    EXPECT_EQ(count_thinking_warnings(), 1u);
  }

  // Creating with thinking off on a non `"balanced"` session does not warn,
  // and prompts cannot enable thinking mid session.
  {
    auto* options = LanguageModelCreateOptions::Create();
    options->setSamplingMode(V8LanguageModelSamplingMode::Enum::kPredictable);
    LanguageModel* session = create_session(options);
    ASSERT_TRUE(session);
    EXPECT_EQ(count_thinking_warnings(), 1u);

    ScriptPromiseTester none_tester(
        script_state, session->prompt(script_state, CreateStringPrompt("hi"),
                                      LanguageModelPromptOptions::Create(),
                                      ASSERT_NO_EXCEPTION));
    none_tester.WaitUntilSettled();
    EXPECT_TRUE(none_tester.IsFulfilled());
    EXPECT_EQ(count_thinking_warnings(), 1u);

    ExpectPromptAndStreamingReject(
        script_state, session,
        CreatePromptOptions(V8LanguageModelThinkingEffort::Enum::kLow),
        DOMExceptionCode::kNotSupportedError);
    EXPECT_EQ(count_thinking_warnings(), 1u);
  }

  // Legacy `temperature` / `topK` with `AIPromptAPIParams` disabled (e.g.
  // extensions) also warns once.
  {
    ScopedAIPromptAPIParamsForTest disabled_params(false);
    ScopedAIPromptAPILegacyParamsForTest scoped_legacy_params(true);
    auto* options = LanguageModelCreateOptions::Create();
    options->setTemperature(0.2);
    options->setTopK(10);
    options->setThinkingEffort(V8LanguageModelThinkingEffort(
        V8LanguageModelThinkingEffort::Enum::kLow));
    LanguageModel* session = create_session(options);
    ASSERT_TRUE(session);
    EXPECT_EQ(count_thinking_warnings(), 2u);
  }

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::AIManager::Name_, {});
}

TEST_F(LanguageModelTest, ThinkingEffortUseCounterAndMetrics) {
  ScopedAIPromptAPIForTest scoped_prompt_api(true);
  ScopedAIPromptAPIThinkingModeForTest scoped_thinking(true);
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  Document& document = scope.GetDocument();
  MockAIManager mock_ai_manager;
  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::AIManager::Name_,
      BindRepeating(&MockAIManager::Bind, Unretained(&mock_ai_manager)));
  base::HistogramTester histogram_tester;

  auto TakeUseCounted = [&](WebFeature feature) {
    bool is_counted = document.IsUseCounted(feature);
    document.ClearUseCounterForTesting(feature);
    return is_counted;
  };
  auto AwaitFulfilled = [&](auto promise) {
    ScriptPromiseTester tester(script_state, std::move(promise));
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsFulfilled());
  };

  // Omitted `thinkingEffort` records neither UMA nor UseCounters.
  AwaitFulfilled(LanguageModel::availability(
      script_state, LanguageModelCreateCoreOptions::Create(),
      ASSERT_NO_EXCEPTION));
  AwaitFulfilled(LanguageModel::create(
      script_state, LanguageModelCreateOptions::Create(), ASSERT_NO_EXCEPTION));
  EXPECT_FALSE(
      TakeUseCounted(WebFeature::kLanguageModel_Create_ThinkingEffort));
  EXPECT_FALSE(
      TakeUseCounted(WebFeature::kLanguageModel_Prompt_ThinkingEffort));

  // `availability({ thinkingEffort })` records UMA only, not UseCounters.
  auto* avail_options = LanguageModelCreateCoreOptions::Create();
  avail_options->setThinkingEffort(V8LanguageModelThinkingEffort::Enum::kLow);
  AwaitFulfilled(LanguageModel::availability(script_state, avail_options,
                                             ASSERT_NO_EXCEPTION));
  EXPECT_FALSE(
      TakeUseCounted(WebFeature::kLanguageModel_Create_ThinkingEffort));
  EXPECT_FALSE(
      TakeUseCounted(WebFeature::kLanguageModel_Prompt_ThinkingEffort));
  histogram_tester.ExpectUniqueSample(
      "AI.LanguageModel.APIUsage.availability.ThinkingEffort",
      mojom::blink::AILanguageModelThinkingEffort::kLow, 1);

  // `create({ thinkingEffort })` records both UMA and the create UseCounter,
  // including explicit `"none"`.
  for (auto effort : {V8LanguageModelThinkingEffort::Enum::kNone,
                      V8LanguageModelThinkingEffort::Enum::kHigh}) {
    auto* create_options = LanguageModelCreateOptions::Create();
    create_options->setThinkingEffort(effort);
    AwaitFulfilled(LanguageModel::create(script_state, create_options,
                                         ASSERT_NO_EXCEPTION));
    EXPECT_TRUE(
        TakeUseCounted(WebFeature::kLanguageModel_Create_ThinkingEffort));
    EXPECT_FALSE(
        TakeUseCounted(WebFeature::kLanguageModel_Prompt_ThinkingEffort));
  }
  histogram_tester.ExpectBucketCount(
      "AI.LanguageModel.APIUsage.create.ThinkingEffort",
      mojom::blink::AILanguageModelThinkingEffort::kNone, 1);
  histogram_tester.ExpectBucketCount(
      "AI.LanguageModel.APIUsage.create.ThinkingEffort",
      mojom::blink::AILanguageModelThinkingEffort::kHigh, 1);
  histogram_tester.ExpectTotalCount(
      "AI.LanguageModel.APIUsage.create.ThinkingEffort", 2);

  // `prompt()` and `promptStreaming()` count only the prompt UseCounter when
  // `thinkingEffort` is set.
  LanguageModel* session = CreateThinkingLanguageModel(
      scope.GetExecutionContext(),
      mojom::blink::AILanguageModelThinkingEffort::kHigh);
  AwaitFulfilled(session->prompt(script_state, CreateStringPrompt("hi"),
                                 LanguageModelPromptOptions::Create(),
                                 ASSERT_NO_EXCEPTION));
  EXPECT_FALSE(
      TakeUseCounted(WebFeature::kLanguageModel_Prompt_ThinkingEffort));

  auto* prompt_options = LanguageModelPromptOptions::Create();
  prompt_options->setThinkingEffort(
      V8LanguageModelThinkingEffort::Enum::kMedium);
  AwaitFulfilled(session->prompt(script_state, CreateStringPrompt("hi"),
                                 prompt_options, ASSERT_NO_EXCEPTION));
  EXPECT_TRUE(TakeUseCounted(WebFeature::kLanguageModel_Prompt_ThinkingEffort));
  EXPECT_FALSE(
      TakeUseCounted(WebFeature::kLanguageModel_Create_ThinkingEffort));

  EXPECT_TRUE(session->promptStreaming(script_state, CreateStringPrompt("hi"),
                                       LanguageModelPromptOptions::Create(),
                                       ASSERT_NO_EXCEPTION));
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return mock_remote_->call_count_ == 3; }));
  EXPECT_FALSE(
      TakeUseCounted(WebFeature::kLanguageModel_Prompt_ThinkingEffort));

  auto* stream_options = LanguageModelPromptOptions::Create();
  stream_options->setThinkingEffort(V8LanguageModelThinkingEffort::Enum::kLow);
  EXPECT_TRUE(session->promptStreaming(script_state, CreateStringPrompt("hi"),
                                       stream_options, ASSERT_NO_EXCEPTION));
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return mock_remote_->call_count_ == 4; }));
  EXPECT_TRUE(TakeUseCounted(WebFeature::kLanguageModel_Prompt_ThinkingEffort));
  EXPECT_FALSE(
      TakeUseCounted(WebFeature::kLanguageModel_Create_ThinkingEffort));

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::AIManager::Name_, {});
}

TEST_F(LanguageModelTest, CreateValidatesToolDeclarations) {
  ScopedTestingPlatformSupport<ToolValidationTestingPlatform> platform;
  ScopedAIPromptAPIForTest scoped_prompt_api(true);
  ScopedAIPromptAPIToolUseForTest scoped_tool_use(true);
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  v8::Isolate* isolate = scope.GetIsolate();
  v8::Local<v8::Context> context = scope.GetContext();

  MockAIManager mock_ai_manager;
  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::AIManager::Name_,
      BindRepeating(&MockAIManager::Bind, Unretained(&mock_ai_manager)));

  auto parse_object = [&](const char* json) {
    return v8::JSON::Parse(context, V8String(isolate, json))
        .ToLocalChecked()
        .As<v8::Object>();
  };

  auto make_tool = [&](const String& name, const String& description,
                       v8::Local<v8::Object> schema) {
    auto* tool = LanguageModelToolDeclaration::Create();
    tool->setName(name);
    tool->setDescription(description);
    tool->setInputSchema(ScriptObject(isolate, schema));
    return tool;
  };

  auto make_options =
      [&](HeapVector<Member<LanguageModelToolDeclaration>> tools) {
        auto* options = LanguageModelCreateOptions::Create();
        auto* expected_tool_call = LanguageModelExpected::Create();
        expected_tool_call->setType(
            V8LanguageModelMessageType::Enum::kToolCall);
        options->setExpectedOutputs({expected_tool_call});
        options->setTools(std::move(tools));
        return options;
      };

  auto expect_rejected_with_type_error =
      [&](HeapVector<Member<LanguageModelToolDeclaration>> tools,
          const char* case_name) {
        SCOPED_TRACE(case_name);
        mock_ai_manager.last_create_options_.reset();
        DummyExceptionStateForTesting exception_state;
        auto promise = LanguageModel::create(
            script_state, make_options(std::move(tools)), exception_state);
        ASSERT_FALSE(exception_state.HadException());

        ScriptPromiseTester tester(script_state, promise);
        tester.WaitUntilSettled();
        ASSERT_TRUE(tester.IsRejected());
        v8::Local<v8::Value> err = tester.Value().V8Value();
        ASSERT_TRUE(err->IsNativeError());
        v8::Local<v8::Value> name_val =
            err.As<v8::Object>()
                ->Get(context, V8String(isolate, "name"))
                .ToLocalChecked();
        EXPECT_EQ(ToBlinkString<String>(isolate, name_val.As<v8::String>(),
                                        ExternalMode::kDoNotExternalize),
                  "TypeError");
        EXPECT_FALSE(mock_ai_manager.last_create_options_);
      };

  // Valid tool succeeds and reaches AIManager::CreateLanguageModel.
  {
    HeapVector<Member<LanguageModelToolDeclaration>> tools;
    tools.push_back(make_tool(
        "get_weather-v1.0", "Fetch weather.",
        parse_object(
            R"({"type":"object","properties":{"city":{"type":"string"}},"required":["city"]})")));
    DummyExceptionStateForTesting exception_state;
    auto promise = LanguageModel::create(
        script_state, make_options(std::move(tools)), exception_state);
    ASSERT_FALSE(exception_state.HadException());
    ScriptPromiseTester tester(script_state, promise);
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsFulfilled());
    ASSERT_TRUE(mock_ai_manager.last_create_options_);
    ASSERT_TRUE(mock_ai_manager.last_create_options_->tools.has_value());
    EXPECT_EQ(mock_ai_manager.last_create_options_->tools->size(), 1u);
  }

  // Invalid tool name (space / leading digit / control token / >64B).
  for (const String& bad_name : {
           String("bad name"),
           String("1leading_digit"),
           String("foo<|turn|>bar"),
           String::FromUtf8(
               std::string(on_device_model::kMaxToolNameLength + 1, 'a')),
       }) {
    HeapVector<Member<LanguageModelToolDeclaration>> tools;
    tools.push_back(
        make_tool(bad_name, "Desc", parse_object(R"({"type":"object"})")));
    expect_rejected_with_type_error(std::move(tools), bad_name.Utf8().c_str());
  }

  // Duplicate tool names.
  {
    HeapVector<Member<LanguageModelToolDeclaration>> tools;
    tools.push_back(
        make_tool("dup", "Desc 1", parse_object(R"({"type":"object"})")));
    tools.push_back(
        make_tool("dup", "Desc 2", parse_object(R"({"type":"object"})")));
    expect_rejected_with_type_error(std::move(tools), "duplicate_name");
  }

  // Oversized description and embedded NUL in description.
  {
    HeapVector<Member<LanguageModelToolDeclaration>> tools;
    tools.push_back(
        make_tool("long_desc",
                  String::FromUtf8(std::string(
                      on_device_model::kMaxToolDescriptionLength + 1, 'd')),
                  parse_object(R"({"type":"object"})")));
    expect_rejected_with_type_error(std::move(tools), "long_description");
  }
  {
    std::string desc_with_nul("hello");
    desc_with_nul.push_back('\0');
    desc_with_nul.append("world");
    HeapVector<Member<LanguageModelToolDeclaration>> tools;
    tools.push_back(make_tool("nul_desc", String::FromUtf8(desc_with_nul),
                              parse_object(R"({"type":"object"})")));
    expect_rejected_with_type_error(std::move(tools), "nul_description");
  }

  // Tool count exceeding kMaxToolCount.
  {
    HeapVector<Member<LanguageModelToolDeclaration>> tools;
    for (size_t i = 0; i <= on_device_model::kMaxToolCount; ++i) {
      tools.push_back(make_tool(StrCat({"tool_", String::Number(i)}), "Desc",
                                parse_object(R"({"type":"object"})")));
    }
    expect_rejected_with_type_error(std::move(tools), "too_many_tools");
  }

  // Invalid property name (Lark breakout attempt).
  {
    HeapVector<Member<LanguageModelToolDeclaration>> tools;
    tools.push_back(make_tool(
        "bad_prop", "Desc",
        parse_object(
            R"({"type":"object","properties":{"bad prop":{"type":"string"}}})")));
    expect_rejected_with_type_error(std::move(tools), "invalid_property_name");
  }

  // `properties` passed as a JS Array (passes V8 IsObject(), rejected by
  // ToolDeclarationValidator).
  {
    HeapVector<Member<LanguageModelToolDeclaration>> tools;
    tools.push_back(
        make_tool("array_props", "Desc",
                  parse_object(R"({"type":"object","properties":[]})")));
    expect_rejected_with_type_error(std::move(tools), "properties_is_array");
  }

  // Excessive schema depth (> kMaxToolSchemaDepth).
  {
    std::string deep = R"({"type":"object","examples":)";
    for (size_t i = 0; i < on_device_model::kMaxToolSchemaDepth; ++i) {
      deep += "[";
    }
    deep += "1";
    for (size_t i = 0; i < on_device_model::kMaxToolSchemaDepth; ++i) {
      deep += "]";
    }
    deep += "}";
    HeapVector<Member<LanguageModelToolDeclaration>> tools;
    tools.push_back(
        make_tool("deep_schema", "Desc", parse_object(deep.c_str())));
    expect_rejected_with_type_error(std::move(tools), "excessive_depth");
  }

  // Oversized enum string.
  {
    std::string long_enum(on_device_model::kMaxToolSchemaEnumStringLength + 1,
                          'e');
    std::string schema_json =
        R"({"type":"object","properties":{"mode":{"type":"string","enum":[")" +
        long_enum + R"("]}}})";
    HeapVector<Member<LanguageModelToolDeclaration>> tools;
    tools.push_back(
        make_tool("long_enum", "Desc", parse_object(schema_json.c_str())));
    expect_rejected_with_type_error(std::move(tools), "long_enum_string");
  }

  // Invalid `required` entry.
  {
    HeapVector<Member<LanguageModelToolDeclaration>> tools;
    tools.push_back(
        make_tool("bad_required", "Desc",
                  parse_object(R"({"type":"object","required":[123]})")));
    expect_rejected_with_type_error(std::move(tools), "non_string_required");
  }

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::AIManager::Name_, {});
}

TEST_F(LanguageModelTest, MeteredNetworkAvailabilityAndCreateRejection) {
  ScopedAIPromptAPIForTest scoped_prompt_api(true);
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();

  MockAIManager mock_ai_manager;
  mock_ai_manager.can_create_result_ =
      mojom::blink::ModelAvailabilityCheckResult::kUnavailableMeteredNetwork;
  base::ScopedClosureRunner unbind_ai_manager =
      BindMockAIManager(scope, mock_ai_manager);

  auto expect_metered_network_issue = [&]() {
    EXPECT_TRUE(GetConsoleWarnings(scope).empty());
    auto& issues = scope.GetPage().GetInspectorIssueStorage();
    ASSERT_EQ(issues.size(), 1u);
    auto* details =
        issues.at(0)->getDetails()->getBuiltInAIIssueDetails(nullptr);
    ASSERT_TRUE(details);
    EXPECT_EQ(details->getApi(),
              protocol::Audits::BuiltInAIApiEnum::LanguageModel);
    EXPECT_EQ(
        details->getReason(),
        protocol::Audits::BuiltInAIIssueReasonEnum::MeteredConnectionBlocked);
    issues.Clear();
  };

  // 1. `LanguageModel.availability()` resolves to "unavailable" and reports a
  // DevTools BuiltInAIIssue explaining the metered network block without
  // logging a duplicate console warning.
  {
    auto promise = LanguageModel::availability(
        script_state, LanguageModelCreateCoreOptions::Create(),
        ASSERT_NO_EXCEPTION);

    ScriptPromiseTester tester(script_state, promise);
    tester.WaitUntilSettled();
    ASSERT_TRUE(tester.IsFulfilled());
    EXPECT_EQ(tester.ValueAsString(), "unavailable");
    expect_metered_network_issue();
  }

  // 2. `LanguageModel.create()` rejects with `NotSupportedError` and
  // `kExceptionMessageModelNotAvailable` while reporting the metered network
  // diagnostic as a DevTools BuiltInAIIssue without a duplicate console
  // warning.
  {
    auto promise = LanguageModel::create(script_state,
                                         LanguageModelCreateOptions::Create(),
                                         ASSERT_NO_EXCEPTION);

    DOMException* dom_exception =
        GetRejectedDOMException(script_state, std::move(promise));
    ASSERT_TRUE(dom_exception);
    EXPECT_EQ(static_cast<DOMExceptionCode>(dom_exception->code()),
              DOMExceptionCode::kNotSupportedError);
    EXPECT_EQ(dom_exception->message(), kExceptionMessageModelNotAvailable);
    expect_metered_network_issue();
  }
}

}  // namespace blink
