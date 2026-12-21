// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/fetch/body_stream_buffer.h"

#include <memory>
#include <optional>

#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/iterable.h"
#include "third_party/blink/renderer/bindings/core/v8/native_value_traits_impl.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/to_v8_traits.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_microtasks_scope.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_readable_stream.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_readable_stream_read_result.h"
#include "third_party/blink/renderer/core/dom/abort_controller.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/fetch/blob_bytes_consumer.h"
#include "third_party/blink/renderer/core/fetch/bytes_consumer_test_util.h"
#include "third_party/blink/renderer/core/fetch/form_data_bytes_consumer.h"
#include "third_party/blink/renderer/core/html/forms/form_data.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/streams/readable_stream.h"
#include "third_party/blink/renderer/core/streams/readable_stream_default_controller_with_script_scope.h"
#include "third_party/blink/renderer/core/streams/readable_stream_default_reader.h"
#include "third_party/blink/renderer/core/streams/test_underlying_source.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_typed_array.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/blob/blob_data.h"
#include "third_party/blink/renderer/platform/blob/blob_url.h"
#include "third_party/blink/renderer/platform/blob/testing/fake_blob.h"
#include "third_party/blink/renderer/platform/blob/testing/fake_blob_registry.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/loader/fetch/bytes_consumer.h"
#include "third_party/blink/renderer/platform/loader/fetch/cached_metadata.h"
#include "third_party/blink/renderer/platform/loader/fetch/script_cached_metadata_handler.h"
#include "third_party/blink/renderer/platform/loader/fetch/text_resource_decoder_options.h"
#include "third_party/blink/renderer/platform/loader/testing/replaying_bytes_consumer.h"
#include "third_party/blink/renderer/platform/network/encoded_form_data.h"
#include "third_party/blink/renderer/platform/scheduler/public/page_scheduler.h"
#include "third_party/blink/renderer/platform/scheduler/test/fake_task_runner.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"

namespace blink {

namespace {

using testing::InSequence;
using testing::Return;
using testing::_;
using testing::SaveArg;
using Checkpoint = testing::StrictMock<testing::MockFunction<void(int)>>;
using MockFetchDataLoaderClient =
    BytesConsumerTestUtil::MockFetchDataLoaderClient;

class BodyStreamBufferTest : public testing::Test {
 protected:
  using Command = ReplayingBytesConsumer::Command;
  ScriptValue Eval(ScriptState* script_state, const char* s) {
    v8::Local<v8::String> source;
    v8::Local<v8::Script> script;
    V8DoNotRunMicrotasksScope microtasks(script_state);
    if (!v8::String::NewFromUtf8(script_state->GetIsolate(), s,
                                 v8::NewStringType::kNormal)
             .ToLocal(&source)) {
      ADD_FAILURE();
      return ScriptValue();
    }
    if (!v8::Script::Compile(script_state->GetContext(), source)
             .ToLocal(&script)) {
      ADD_FAILURE() << "Compilation fails";
      return ScriptValue();
    }
    return ScriptValue(
        script_state->GetIsolate(),
        script->Run(script_state->GetContext()).ToLocalChecked());
  }
  ScriptValue EvalWithPrintingError(ScriptState* script_state, const char* s) {
    v8::TryCatch block(script_state->GetIsolate());
    ScriptValue r = Eval(script_state, s);
    if (block.HasCaught()) {
      ADD_FAILURE() << ToCoreString(script_state->GetIsolate(),
                                    block.Exception()
                                        ->ToString(script_state->GetContext())
                                        .ToLocalChecked())
                           .Utf8();
      block.ReThrow();
    }
    return r;
  }
  scoped_refptr<BlobDataHandle> CreateBlob(const String& body) {
    auto data = std::make_unique<BlobData>();
    data->AppendText(body, false);
    uint64_t length = data->length();
    return BlobDataHandle::Create(std::move(data), length);
  }
  String UnpackReadChunkAsString(ScriptState* script_state,
                                 ScriptValue read_result) {
    bool done = false;
    v8::Local<v8::Value> value;
    if (!read_result.V8Value()->IsObject() ||
        !V8UnpackIterationResult(script_state,
                                 read_result.V8Value().As<v8::Object>(), &value,
                                 &done)) {
      ADD_FAILURE() << "unable to unpack read result";
      return String();
    }
    EXPECT_FALSE(done);
    auto array = NativeValueTraits<NotShared<DOMUint8Array>>::NativeValue(
        script_state->GetIsolate(), value, IGNORE_EXCEPTION);
    if (!array) {
      ADD_FAILURE() << "read result value is not a Uint8Array";
      return String();
    }
    return String(array->ByteSpan());
  }

 private:
  test::TaskEnvironment task_environment;
};

class MockFetchDataLoader : public FetchDataLoader {
 public:
  // Cancel() gets called during garbage collection after the test is
  // finished. Since most tests don't care about this, use NiceMock so that the
  // calls to Cancel() are ignored.
  static testing::NiceMock<MockFetchDataLoader>* Create() {
    return MakeGarbageCollected<testing::NiceMock<MockFetchDataLoader>>();
  }

  MOCK_METHOD2(Start, void(BytesConsumer*, FetchDataLoader::Client*));
  MOCK_METHOD0(Cancel, void());

 protected:
  MockFetchDataLoader() = default;
};

TEST_F(BodyStreamBufferTest, Tee) {
  V8TestingScope scope;
  NonThrowableExceptionState exception_state;
  Checkpoint checkpoint;
  auto* client1 = MakeGarbageCollected<MockFetchDataLoaderClient>();
  auto* client2 = MakeGarbageCollected<MockFetchDataLoaderClient>();

  InSequence s;
  EXPECT_CALL(checkpoint, Call(0));
  EXPECT_CALL(*client1, DidFetchDataLoadedString(String("hello, world")));
  EXPECT_CALL(checkpoint, Call(1));
  EXPECT_CALL(checkpoint, Call(2));
  EXPECT_CALL(*client2, DidFetchDataLoadedString(String("hello, world")));
  EXPECT_CALL(checkpoint, Call(3));
  EXPECT_CALL(checkpoint, Call(4));

  scoped_refptr<BlobDataHandle> cached_metadata = CreateBlob("side data");

  ReplayingBytesConsumer* src = MakeGarbageCollected<ReplayingBytesConsumer>(
      scope.GetDocument().GetTaskRunner(TaskType::kNetworking));
  src->Add(Command(Command::kData, "hello, "));
  src->Add(Command(Command::kData, "world"));
  src->Add(Command(Command::kDone));
  BodyStreamBuffer* buffer = BodyStreamBuffer::Create(
      scope.GetScriptState(), src,
      /*signal=*/nullptr,
      /*cached_metadata_handler=*/nullptr, cached_metadata);
  EXPECT_EQ(cached_metadata, buffer->GetCachedMetadataForTesting());

  BodyStreamBuffer* new1;
  BodyStreamBuffer* new2;
  buffer->Tee(&new1, &new2, exception_state);

  EXPECT_TRUE(buffer->IsStreamLocked());
  EXPECT_TRUE(buffer->IsStreamDisturbed());

  EXPECT_EQ(nullptr, buffer->GetCachedMetadataForTesting());
  EXPECT_EQ(cached_metadata, new1->GetCachedMetadataForTesting());
  EXPECT_EQ(cached_metadata, new2->GetCachedMetadataForTesting());

  checkpoint.Call(0);
  new1->StartLoading(FetchDataLoader::CreateLoaderAsString(
                         TextResourceDecoderOptions::CreateUTF8Decode()),
                     client1, exception_state);
  checkpoint.Call(1);
  test::RunPendingTasks();
  checkpoint.Call(2);

  new2->StartLoading(FetchDataLoader::CreateLoaderAsString(
                         TextResourceDecoderOptions::CreateUTF8Decode()),
                     client2, exception_state);
  checkpoint.Call(3);
  test::RunPendingTasks();
  checkpoint.Call(4);
}

TEST_F(BodyStreamBufferTest, TeeFromHandleMadeFromStream) {
  V8TestingScope scope;
  NonThrowableExceptionState exception_state;

  auto* underlying_source =
      MakeGarbageCollected<TestUnderlyingSource>(scope.GetScriptState());
  auto* chunk1 = DOMUint8Array::Create(std::array<uint8_t, 2>{0x41, 0x42});
  auto* chunk2 = DOMUint8Array::Create(std::array<uint8_t, 2>{0x55, 0x58});

  auto* stream = ReadableStream::CreateWithCountQueueingStrategy(
      scope.GetScriptState(), underlying_source, 0);
  ASSERT_TRUE(stream);

  underlying_source->Enqueue(ScriptValue(
      scope.GetIsolate(),
      ToV8Traits<DOMUint8Array>::ToV8(scope.GetScriptState(), chunk1)));
  underlying_source->Enqueue(ScriptValue(
      scope.GetIsolate(),
      ToV8Traits<DOMUint8Array>::ToV8(scope.GetScriptState(), chunk2)));
  underlying_source->Close();

  Checkpoint checkpoint;
  auto* client1 = MakeGarbageCollected<MockFetchDataLoaderClient>();
  auto* client2 = MakeGarbageCollected<MockFetchDataLoaderClient>();

  InSequence s;
  EXPECT_CALL(checkpoint, Call(1));
  EXPECT_CALL(*client1, DidFetchDataLoadedString(String("ABUX")));
  EXPECT_CALL(checkpoint, Call(2));
  EXPECT_CALL(checkpoint, Call(3));
  EXPECT_CALL(*client2, DidFetchDataLoadedString(String("ABUX")));
  EXPECT_CALL(checkpoint, Call(4));

  BodyStreamBuffer* buffer = MakeGarbageCollected<BodyStreamBuffer>(
      scope.GetScriptState(), stream, /*cached_metadta_handler=*/nullptr);

  BodyStreamBuffer* new1;
  BodyStreamBuffer* new2;
  buffer->Tee(&new1, &new2, exception_state);

  EXPECT_TRUE(buffer->IsStreamLocked());
  // Note that this behavior is slightly different from for the behavior of
  // a BodyStreamBuffer made from a BytesConsumer. See the above test. In this
  // test, the stream will get disturbed when the microtask is performed.
  // TODO(yhirano): A uniformed behavior is preferred.
  EXPECT_FALSE(buffer->IsStreamDisturbed());

  scope.PerformMicrotaskCheckpoint();

  EXPECT_TRUE(buffer->IsStreamLocked());
  EXPECT_TRUE(buffer->IsStreamDisturbed());

  new1->StartLoading(FetchDataLoader::CreateLoaderAsString(
                         TextResourceDecoderOptions::CreateUTF8Decode()),
                     client1, exception_state);
  checkpoint.Call(1);
  test::RunPendingTasks();
  checkpoint.Call(2);

  new2->StartLoading(FetchDataLoader::CreateLoaderAsString(
                         TextResourceDecoderOptions::CreateUTF8Decode()),
                     client2, exception_state);
  checkpoint.Call(3);
  test::RunPendingTasks();
  checkpoint.Call(4);
}

TEST_F(BodyStreamBufferTest, CreateProxy) {
  V8TestingScope scope;
  Checkpoint checkpoint;
  auto* client = MakeGarbageCollected<MockFetchDataLoaderClient>();

  InSequence s;
  EXPECT_CALL(checkpoint, Call(1));
  EXPECT_CALL(*client, DidFetchDataLoadedString(String("hello, world")));
  EXPECT_CALL(checkpoint, Call(2));

  ReplayingBytesConsumer* src = MakeGarbageCollected<ReplayingBytesConsumer>(
      scope.GetDocument().GetTaskRunner(TaskType::kNetworking));
  src->Add(Command(Command::kWait));
  src->Add(Command(Command::kData, "hello, "));
  src->Add(Command(Command::kData, "world"));
  src->Add(Command(Command::kDone));
  BodyStreamBuffer* buffer =
      BodyStreamBuffer::Create(scope.GetScriptState(), src,
                               /*abort_signal=*/nullptr,
                               /*cached_metadata_handler=*/nullptr);
  ReadableStream* stream = buffer->Stream();

  BodyStreamBuffer* proxy = buffer->CreateProxy(ASSERT_NO_EXCEPTION);
  ASSERT_TRUE(proxy);

  // The original buffer keeps its stream object, which is now closed, locked
  // and disturbed.
  EXPECT_EQ(stream, buffer->Stream());
  EXPECT_TRUE(buffer->IsStreamClosed());
  EXPECT_TRUE(buffer->IsStreamLocked());
  EXPECT_TRUE(buffer->IsStreamDisturbed());

  // The proxy has a new, unused stream and takes over the source.
  EXPECT_NE(stream, proxy->Stream());
  EXPECT_TRUE(proxy->IsStreamReadable());
  EXPECT_FALSE(proxy->IsStreamLocked());
  EXPECT_FALSE(proxy->IsStreamDisturbed());
  EXPECT_FALSE(proxy->IsMadeFromReadableStream());
  EXPECT_FALSE(src->IsCancelled());

  proxy->StartLoading(FetchDataLoader::CreateLoaderAsString(
                          TextResourceDecoderOptions::CreateUTF8Decode()),
                      client, ASSERT_NO_EXCEPTION);
  checkpoint.Call(1);
  test::RunPendingTasks();
  checkpoint.Call(2);
}

TEST_F(BodyStreamBufferTest, CreateProxyFromBufferMadeFromStream) {
  V8TestingScope scope;
  Checkpoint checkpoint;
  auto* client = MakeGarbageCollected<MockFetchDataLoaderClient>();

  InSequence s;
  EXPECT_CALL(checkpoint, Call(1));
  EXPECT_CALL(*client, DidFetchDataLoadedString(String("ABUX")));
  EXPECT_CALL(checkpoint, Call(2));

  auto* underlying_source =
      MakeGarbageCollected<TestUnderlyingSource>(scope.GetScriptState());
  auto* chunk1 = DOMUint8Array::Create(std::array<uint8_t, 2>{0x41, 0x42});
  auto* chunk2 = DOMUint8Array::Create(std::array<uint8_t, 2>{0x55, 0x58});

  auto* stream = ReadableStream::CreateWithCountQueueingStrategy(
      scope.GetScriptState(), underlying_source, 0);
  ASSERT_TRUE(stream);

  underlying_source->Enqueue(ScriptValue(
      scope.GetIsolate(),
      ToV8Traits<DOMUint8Array>::ToV8(scope.GetScriptState(), chunk1)));
  underlying_source->Enqueue(ScriptValue(
      scope.GetIsolate(),
      ToV8Traits<DOMUint8Array>::ToV8(scope.GetScriptState(), chunk2)));
  underlying_source->Close();

  BodyStreamBuffer* buffer = MakeGarbageCollected<BodyStreamBuffer>(
      scope.GetScriptState(), stream, /*cached_metadata_handler=*/nullptr);

  BodyStreamBuffer* proxy = buffer->CreateProxy(ASSERT_NO_EXCEPTION);
  ASSERT_TRUE(proxy);

  // Unlike Tee() (see TeeFromHandleMadeFromStream), creating a proxy disturbs
  // the stream synchronously rather than on the first read.
  EXPECT_EQ(stream, buffer->Stream());
  EXPECT_TRUE(buffer->IsStreamLocked());
  EXPECT_TRUE(buffer->IsStreamDisturbed());
  // Unlike in CreateProxy, the stream is not closed yet, because the proxy
  // reads the data through it. Script cannot observe this while the stream is
  // locked, so the standard does not require it either way.
  EXPECT_FALSE(buffer->IsStreamClosed());

  EXPECT_NE(stream, proxy->Stream());
  EXPECT_TRUE(proxy->IsStreamReadable());
  EXPECT_FALSE(proxy->IsStreamLocked());
  EXPECT_FALSE(proxy->IsStreamDisturbed());
  // The body still has no source and an unknown length.
  EXPECT_TRUE(proxy->IsMadeFromReadableStream());
  EXPECT_FALSE(underlying_source->IsCancelled());

  proxy->StartLoading(FetchDataLoader::CreateLoaderAsString(
                          TextResourceDecoderOptions::CreateUTF8Decode()),
                      client, ASSERT_NO_EXCEPTION);
  checkpoint.Call(1);
  test::RunPendingTasks();
  checkpoint.Call(2);

  // Reading the proxy to the end drains the original stream.
  EXPECT_TRUE(buffer->IsStreamClosed());
  EXPECT_FALSE(underlying_source->IsCancelled());
}

TEST_F(BodyStreamBufferTest, TeeProxyFromBufferMadeFromStream) {
  V8TestingScope scope;
  Checkpoint checkpoint;
  auto* client1 = MakeGarbageCollected<MockFetchDataLoaderClient>();
  auto* client2 = MakeGarbageCollected<MockFetchDataLoaderClient>();

  InSequence s;
  EXPECT_CALL(checkpoint, Call(1));
  EXPECT_CALL(*client1, DidFetchDataLoadedString(String("ABUX")));
  EXPECT_CALL(checkpoint, Call(2));
  EXPECT_CALL(checkpoint, Call(3));
  EXPECT_CALL(*client2, DidFetchDataLoadedString(String("ABUX")));
  EXPECT_CALL(checkpoint, Call(4));

  auto* underlying_source =
      MakeGarbageCollected<TestUnderlyingSource>(scope.GetScriptState());
  auto* chunk1 = DOMUint8Array::Create(std::array<uint8_t, 2>{0x41, 0x42});
  auto* chunk2 = DOMUint8Array::Create(std::array<uint8_t, 2>{0x55, 0x58});

  auto* stream = ReadableStream::CreateWithCountQueueingStrategy(
      scope.GetScriptState(), underlying_source, 0);
  ASSERT_TRUE(stream);

  underlying_source->Enqueue(ScriptValue(
      scope.GetIsolate(),
      ToV8Traits<DOMUint8Array>::ToV8(scope.GetScriptState(), chunk1)));
  underlying_source->Enqueue(ScriptValue(
      scope.GetIsolate(),
      ToV8Traits<DOMUint8Array>::ToV8(scope.GetScriptState(), chunk2)));
  underlying_source->Close();

  BodyStreamBuffer* buffer = MakeGarbageCollected<BodyStreamBuffer>(
      scope.GetScriptState(), stream, /*cached_metadata_handler=*/nullptr);
  BodyStreamBuffer* proxy = buffer->CreateProxy(ASSERT_NO_EXCEPTION);
  ASSERT_TRUE(proxy);

  // This is what cloning a Request made from another Request does.
  BodyStreamBuffer* new1;
  BodyStreamBuffer* new2;
  proxy->Tee(&new1, &new2, ASSERT_NO_EXCEPTION);
  ASSERT_TRUE(new1);
  ASSERT_TRUE(new2);
  EXPECT_TRUE(proxy->IsStreamLocked());

  new1->StartLoading(FetchDataLoader::CreateLoaderAsString(
                         TextResourceDecoderOptions::CreateUTF8Decode()),
                     client1, ASSERT_NO_EXCEPTION);
  checkpoint.Call(1);
  test::RunPendingTasks();
  checkpoint.Call(2);

  new2->StartLoading(FetchDataLoader::CreateLoaderAsString(
                         TextResourceDecoderOptions::CreateUTF8Decode()),
                     client2, ASSERT_NO_EXCEPTION);
  checkpoint.Call(3);
  test::RunPendingTasks();
  checkpoint.Call(4);
}

TEST_F(BodyStreamBufferTest, CreateProxyFromClosedHandle) {
  V8TestingScope scope;
  Checkpoint checkpoint;
  auto* client = MakeGarbageCollected<MockFetchDataLoaderClient>();

  InSequence s;
  EXPECT_CALL(checkpoint, Call(1));
  EXPECT_CALL(*client, DidFetchDataLoadedString(String("")));
  EXPECT_CALL(checkpoint, Call(2));

  BodyStreamBuffer* buffer = BodyStreamBuffer::Create(
      scope.GetScriptState(), BytesConsumer::CreateClosed(),
      /*abort_signal=*/nullptr, /*cached_metadata_handler=*/nullptr);
  EXPECT_TRUE(buffer->IsStreamClosed());

  BodyStreamBuffer* proxy = buffer->CreateProxy(ASSERT_NO_EXCEPTION);
  ASSERT_TRUE(proxy);

  EXPECT_TRUE(buffer->IsStreamLocked());
  EXPECT_TRUE(buffer->IsStreamDisturbed());

  EXPECT_TRUE(proxy->IsStreamClosed());
  EXPECT_FALSE(proxy->IsStreamLocked());
  EXPECT_FALSE(proxy->IsStreamDisturbed());

  checkpoint.Call(1);
  proxy->StartLoading(FetchDataLoader::CreateLoaderAsString(
                          TextResourceDecoderOptions::CreateUTF8Decode()),
                      client, ASSERT_NO_EXCEPTION);
  checkpoint.Call(2);
}

TEST_F(BodyStreamBufferTest, CreateProxyFromErroredHandle) {
  V8TestingScope scope;
  Checkpoint checkpoint;
  auto* client = MakeGarbageCollected<MockFetchDataLoaderClient>();

  InSequence s;
  EXPECT_CALL(checkpoint, Call(1));
  EXPECT_CALL(*client, DidFetchDataLoadFailed());
  EXPECT_CALL(checkpoint, Call(2));

  BodyStreamBuffer* buffer = BodyStreamBuffer::Create(
      scope.GetScriptState(),
      BytesConsumer::CreateErrored(BytesConsumer::Error()),
      /*abort_signal=*/nullptr, /*cached_metadata_handler=*/nullptr);
  EXPECT_TRUE(buffer->IsStreamErrored());

  BodyStreamBuffer* proxy = buffer->CreateProxy(ASSERT_NO_EXCEPTION);
  ASSERT_TRUE(proxy);

  EXPECT_TRUE(buffer->IsStreamLocked());
  EXPECT_TRUE(buffer->IsStreamDisturbed());

  EXPECT_TRUE(proxy->IsStreamErrored());
  EXPECT_FALSE(proxy->IsStreamLocked());
  EXPECT_FALSE(proxy->IsStreamDisturbed());

  checkpoint.Call(1);
  proxy->StartLoading(FetchDataLoader::CreateLoaderAsString(
                          TextResourceDecoderOptions::CreateUTF8Decode()),
                      client, ASSERT_NO_EXCEPTION);
  checkpoint.Call(2);
}

TEST_F(BodyStreamBufferTest, CreateProxyKeepsAbortSignal) {
  V8TestingScope scope;
  ReplayingBytesConsumer* src = MakeGarbageCollected<ReplayingBytesConsumer>(
      scope.GetDocument().GetTaskRunner(TaskType::kNetworking));
  auto* controller = AbortController::Create(scope.GetScriptState());
  BodyStreamBuffer* buffer = BodyStreamBuffer::Create(
      scope.GetScriptState(), src, controller->signal(),
      /*cached_metadata_handler=*/nullptr);

  BodyStreamBuffer* proxy = buffer->CreateProxy(ASSERT_NO_EXCEPTION);
  ASSERT_TRUE(proxy);
  EXPECT_FALSE(proxy->IsAborted());
  EXPECT_FALSE(src->IsCancelled());

  controller->abort(scope.GetScriptState());

  EXPECT_TRUE(proxy->IsAborted());
  EXPECT_TRUE(proxy->IsStreamErrored());
  EXPECT_TRUE(src->IsCancelled());
}

TEST_F(BodyStreamBufferTest, CreateProxyAfterContextDestroyedThrows) {
  V8TestingScope scope;
  BytesConsumer* src = MakeGarbageCollected<ReplayingBytesConsumer>(
      scope.GetDocument().GetTaskRunner(TaskType::kNetworking));
  BodyStreamBuffer* buffer =
      BodyStreamBuffer::Create(scope.GetScriptState(), src,
                               /*abort_signal=*/nullptr,
                               /*cached_metadata_handler=*/nullptr);

  scope.GetExecutionContext()->NotifyContextDestroyed();

  DummyExceptionStateForTesting exception_state;
  EXPECT_EQ(nullptr, buffer->CreateProxy(exception_state));
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
            exception_state.CodeAs<DOMExceptionCode>());

  // A failed call leaves the stream usable.
  EXPECT_FALSE(buffer->IsStreamLocked());
  EXPECT_FALSE(buffer->IsStreamDisturbed());
}

TEST_F(BodyStreamBufferTest, DrainAsBlobDataHandle) {
  V8TestingScope scope;
  scoped_refptr<BlobDataHandle> blob_data_handle = CreateBlob("hello");
  scoped_refptr<BlobDataHandle> cached_metadata = CreateBlob("side data");
  BodyStreamBuffer* buffer = BodyStreamBuffer::Create(
      scope.GetScriptState(),
      MakeGarbageCollected<BlobBytesConsumer>(scope.GetExecutionContext(),
                                              blob_data_handle),
      /*abort_signal=*/nullptr, /*cached_metadata_handler=*/nullptr,
      cached_metadata);

  EXPECT_FALSE(buffer->IsStreamLocked());
  EXPECT_FALSE(buffer->IsStreamDisturbed());
  EXPECT_EQ(cached_metadata, buffer->GetCachedMetadataForTesting());
  scoped_refptr<BlobDataHandle> output_blob_data_handle =
      buffer->DrainAsBlobDataHandle(
          BytesConsumer::BlobSizePolicy::kAllowBlobWithInvalidSize,
          ASSERT_NO_EXCEPTION);

  EXPECT_TRUE(buffer->IsStreamLocked());
  EXPECT_TRUE(buffer->IsStreamDisturbed());
  EXPECT_EQ(nullptr, buffer->GetCachedMetadataForTesting());
  EXPECT_EQ(blob_data_handle, output_blob_data_handle);
}

TEST_F(BodyStreamBufferTest, DrainAsBlobDataHandleReturnsNull) {
  V8TestingScope scope;
  // This BytesConsumer is not drainable.
  BytesConsumer* src = MakeGarbageCollected<ReplayingBytesConsumer>(
      scope.GetDocument().GetTaskRunner(TaskType::kNetworking));
  scoped_refptr<BlobDataHandle> cached_metadata = CreateBlob("side data");
  BodyStreamBuffer* buffer = BodyStreamBuffer::Create(
      scope.GetScriptState(), src,
      /*abort_signal=*/nullptr, /*cached_metadata_handler=*/nullptr,
      cached_metadata);

  EXPECT_FALSE(buffer->IsStreamLocked());
  EXPECT_FALSE(buffer->IsStreamDisturbed());
  EXPECT_EQ(cached_metadata, buffer->GetCachedMetadataForTesting());

  EXPECT_FALSE(buffer->DrainAsBlobDataHandle(
      BytesConsumer::BlobSizePolicy::kAllowBlobWithInvalidSize,
      ASSERT_NO_EXCEPTION));

  EXPECT_FALSE(buffer->IsStreamLocked());
  EXPECT_FALSE(buffer->IsStreamDisturbed());
  EXPECT_EQ(cached_metadata, buffer->GetCachedMetadataForTesting());
}

TEST_F(BodyStreamBufferTest,
       DrainAsBlobFromBufferMadeFromBufferMadeFromStream) {
  V8TestingScope scope;
  NonThrowableExceptionState exception_state;
  auto* stream =
      ReadableStream::Create(scope.GetScriptState(), exception_state);
  ASSERT_TRUE(stream);
  BodyStreamBuffer* buffer = MakeGarbageCollected<BodyStreamBuffer>(
      scope.GetScriptState(), stream, /*cached_metadata_handler=*/nullptr);

  EXPECT_FALSE(buffer->IsStreamLocked());
  EXPECT_FALSE(buffer->IsStreamDisturbed());
  EXPECT_TRUE(buffer->IsStreamReadable());

  EXPECT_FALSE(buffer->DrainAsBlobDataHandle(
      BytesConsumer::BlobSizePolicy::kAllowBlobWithInvalidSize,
      ASSERT_NO_EXCEPTION));

  EXPECT_FALSE(buffer->IsStreamLocked());
  EXPECT_FALSE(buffer->IsStreamDisturbed());
  EXPECT_TRUE(buffer->IsStreamReadable());
}

TEST_F(BodyStreamBufferTest, DrainAsFormData) {
  V8TestingScope scope;
  auto* data = MakeGarbageCollected<FormData>(Utf8Encoding());
  data->append("name1", "value1");
  data->append("name2", "value2");
  scoped_refptr<EncodedFormData> input_form_data =
      data->EncodeMultiPartFormData();
  scoped_refptr<BlobDataHandle> cached_metadata = CreateBlob("side data");

  BodyStreamBuffer* buffer = BodyStreamBuffer::Create(
      scope.GetScriptState(),
      MakeGarbageCollected<FormDataBytesConsumer>(scope.GetExecutionContext(),
                                                  input_form_data),
      /*abort_signal=*/nullptr, /*cached_metadata_handler=*/nullptr,
      cached_metadata);

  EXPECT_FALSE(buffer->IsStreamLocked());
  EXPECT_FALSE(buffer->IsStreamDisturbed());
  EXPECT_EQ(cached_metadata, buffer->GetCachedMetadataForTesting());
  scoped_refptr<EncodedFormData> output_form_data =
      buffer->DrainAsFormData(ASSERT_NO_EXCEPTION);

  EXPECT_TRUE(buffer->IsStreamLocked());
  EXPECT_TRUE(buffer->IsStreamDisturbed());
  EXPECT_EQ(nullptr, buffer->GetCachedMetadataForTesting());
  EXPECT_EQ(output_form_data->FlattenToString(),
            input_form_data->FlattenToString());
}

TEST_F(BodyStreamBufferTest, DrainAsFormDataReturnsNull) {
  V8TestingScope scope;
  // This BytesConsumer is not drainable.
  BytesConsumer* src = MakeGarbageCollected<ReplayingBytesConsumer>(
      scope.GetDocument().GetTaskRunner(TaskType::kNetworking));
  scoped_refptr<BlobDataHandle> cached_metadata = CreateBlob("side data");
  BodyStreamBuffer* buffer = BodyStreamBuffer::Create(
      scope.GetScriptState(), src,
      /*abort_signal=*/nullptr, /*cached_metadata_handler=*/nullptr,
      cached_metadata);

  EXPECT_FALSE(buffer->IsStreamLocked());
  EXPECT_FALSE(buffer->IsStreamDisturbed());
  EXPECT_EQ(cached_metadata, buffer->GetCachedMetadataForTesting());

  EXPECT_FALSE(buffer->DrainAsFormData(ASSERT_NO_EXCEPTION));

  EXPECT_FALSE(buffer->IsStreamLocked());
  EXPECT_FALSE(buffer->IsStreamDisturbed());
  EXPECT_EQ(cached_metadata, buffer->GetCachedMetadataForTesting());
}

TEST_F(BodyStreamBufferTest,
       DrainAsFormDataFromBufferMadeFromBufferMadeFromStream) {
  V8TestingScope scope;
  NonThrowableExceptionState exception_state;
  auto* stream =
      ReadableStream::Create(scope.GetScriptState(), exception_state);
  BodyStreamBuffer* buffer = MakeGarbageCollected<BodyStreamBuffer>(
      scope.GetScriptState(), stream, /*cached_metadata_handler=*/nullptr);

  EXPECT_FALSE(buffer->IsStreamLocked());
  EXPECT_FALSE(buffer->IsStreamDisturbed());
  EXPECT_TRUE(buffer->IsStreamReadable());

  EXPECT_FALSE(buffer->DrainAsFormData(ASSERT_NO_EXCEPTION));

  EXPECT_FALSE(buffer->IsStreamLocked());
  EXPECT_FALSE(buffer->IsStreamDisturbed());
  EXPECT_TRUE(buffer->IsStreamReadable());
}

TEST_F(BodyStreamBufferTest, LoadBodyStreamBufferAsArrayBuffer) {
  V8TestingScope scope;
  Checkpoint checkpoint;
  auto* client = MakeGarbageCollected<MockFetchDataLoaderClient>();
  DOMArrayBuffer* array_buffer = nullptr;

  InSequence s;
  EXPECT_CALL(checkpoint, Call(1));
  EXPECT_CALL(*client, DidFetchDataLoadedArrayBufferMock(_))
      .WillOnce(SaveArg<0>(&array_buffer));
  EXPECT_CALL(checkpoint, Call(2));

  ReplayingBytesConsumer* src = MakeGarbageCollected<ReplayingBytesConsumer>(
      scope.GetDocument().GetTaskRunner(TaskType::kNetworking));
  src->Add(Command(Command::kWait));
  src->Add(Command(Command::kData, "hello"));
  src->Add(Command(Command::kDone));
  scoped_refptr<BlobDataHandle> cached_metadata = CreateBlob("side data");
  BodyStreamBuffer* buffer = BodyStreamBuffer::Create(
      scope.GetScriptState(), src,
      /*abort_signal=*/nullptr, /*cached_metadata_handler=*/nullptr,
      cached_metadata);
  EXPECT_EQ(cached_metadata, buffer->GetCachedMetadataForTesting());
  buffer->StartLoading(FetchDataLoader::CreateLoaderAsArrayBuffer(), client,
                       ASSERT_NO_EXCEPTION);

  EXPECT_EQ(nullptr, buffer->GetCachedMetadataForTesting());
  EXPECT_TRUE(buffer->IsStreamLocked());
  EXPECT_TRUE(buffer->IsStreamDisturbed());

  checkpoint.Call(1);
  test::RunPendingTasks();
  checkpoint.Call(2);

  EXPECT_TRUE(buffer->IsStreamLocked());
  EXPECT_TRUE(buffer->IsStreamDisturbed());
  ASSERT_TRUE(array_buffer);
  EXPECT_EQ("hello", String(array_buffer->ByteSpan()));
}

class BodyStreamBufferBlobTest : public BodyStreamBufferTest {
 public:
  BodyStreamBufferBlobTest()
      : fake_task_runner_(base::MakeRefCounted<scheduler::FakeTaskRunner>()),
        blob_registry_receiver_(
            &fake_blob_registry_,
            blob_registry_remote_.BindNewPipeAndPassReceiver()) {
    BlobDataHandle::SetBlobRegistryForTesting(blob_registry_remote_.get());
  }

  ~BodyStreamBufferBlobTest() override {
    BlobDataHandle::SetBlobRegistryForTesting(nullptr);
  }

 protected:
  scoped_refptr<scheduler::FakeTaskRunner> fake_task_runner_;

 private:
  FakeBlobRegistry fake_blob_registry_;
  mojo::Remote<mojom::blink::BlobRegistry> blob_registry_remote_;
  mojo::Receiver<mojom::blink::BlobRegistry> blob_registry_receiver_;
};

TEST_F(BodyStreamBufferBlobTest, LoadBodyStreamBufferAsBlob) {
  V8TestingScope scope;
  Checkpoint checkpoint;
  auto* client = MakeGarbageCollected<MockFetchDataLoaderClient>();
  scoped_refptr<BlobDataHandle> blob_data_handle;

  InSequence s;
  EXPECT_CALL(checkpoint, Call(1));
  EXPECT_CALL(*client, DidFetchDataLoadedBlobHandleMock(_))
      .WillOnce(SaveArg<0>(&blob_data_handle));
  EXPECT_CALL(checkpoint, Call(2));

  ReplayingBytesConsumer* src = MakeGarbageCollected<ReplayingBytesConsumer>(
      scope.GetDocument().GetTaskRunner(TaskType::kNetworking));
  src->Add(Command(Command::kWait));
  src->Add(Command(Command::kData, "hello"));
  src->Add(Command(Command::kDone));
  scoped_refptr<BlobDataHandle> cached_metadata = CreateBlob("side data");
  BodyStreamBuffer* buffer = BodyStreamBuffer::Create(
      scope.GetScriptState(), src,
      /*abort_signal=*/nullptr, /*cached_metadata_handler=*/nullptr,
      cached_metadata);
  EXPECT_EQ(cached_metadata, buffer->GetCachedMetadataForTesting());
  buffer->StartLoading(FetchDataLoader::CreateLoaderAsBlobHandle(
                           "text/plain", fake_task_runner_),
                       client, ASSERT_NO_EXCEPTION);

  EXPECT_EQ(nullptr, buffer->GetCachedMetadataForTesting());
  EXPECT_TRUE(buffer->IsStreamLocked());
  EXPECT_TRUE(buffer->IsStreamDisturbed());

  checkpoint.Call(1);
  fake_task_runner_->RunUntilIdle();
  test::RunPendingTasks();
  checkpoint.Call(2);

  EXPECT_TRUE(buffer->IsStreamLocked());
  EXPECT_TRUE(buffer->IsStreamDisturbed());
  EXPECT_EQ(5u, blob_data_handle->size());
}

TEST_F(BodyStreamBufferTest, LoadBodyStreamBufferAsString) {
  V8TestingScope scope;
  Checkpoint checkpoint;
  auto* client = MakeGarbageCollected<MockFetchDataLoaderClient>();

  InSequence s;
  EXPECT_CALL(checkpoint, Call(1));
  EXPECT_CALL(*client, DidFetchDataLoadedString(String("hello")));
  EXPECT_CALL(checkpoint, Call(2));

  ReplayingBytesConsumer* src = MakeGarbageCollected<ReplayingBytesConsumer>(
      scope.GetDocument().GetTaskRunner(TaskType::kNetworking));
  src->Add(Command(Command::kWait));
  src->Add(Command(Command::kData, "hello"));
  src->Add(Command(Command::kDone));
  scoped_refptr<BlobDataHandle> cached_metadata = CreateBlob("side data");
  BodyStreamBuffer* buffer = BodyStreamBuffer::Create(
      scope.GetScriptState(), src,
      /*abort_signal=*/nullptr, /*cached_metadata_handler=*/nullptr,
      cached_metadata);
  EXPECT_EQ(cached_metadata, buffer->GetCachedMetadataForTesting());
  buffer->StartLoading(FetchDataLoader::CreateLoaderAsString(
                           TextResourceDecoderOptions::CreateUTF8Decode()),
                       client, ASSERT_NO_EXCEPTION);

  EXPECT_EQ(nullptr, buffer->GetCachedMetadataForTesting());
  EXPECT_TRUE(buffer->IsStreamLocked());
  EXPECT_TRUE(buffer->IsStreamDisturbed());

  checkpoint.Call(1);
  test::RunPendingTasks();
  checkpoint.Call(2);

  EXPECT_TRUE(buffer->IsStreamLocked());
  EXPECT_TRUE(buffer->IsStreamDisturbed());
}

TEST_F(BodyStreamBufferTest, LoadClosedHandle) {
  V8TestingScope scope;
  Checkpoint checkpoint;
  auto* client = MakeGarbageCollected<MockFetchDataLoaderClient>();

  InSequence s;
  EXPECT_CALL(checkpoint, Call(1));
  EXPECT_CALL(*client, DidFetchDataLoadedString(String("")));
  EXPECT_CALL(checkpoint, Call(2));

  scoped_refptr<BlobDataHandle> cached_metadata = CreateBlob("side data");
  BodyStreamBuffer* buffer = BodyStreamBuffer::Create(
      scope.GetScriptState(), BytesConsumer::CreateClosed(),
      /*abort_signal=*/nullptr, /*cached_metadata_handler=*/nullptr,
      cached_metadata);

  EXPECT_TRUE(buffer->IsStreamClosed());

  EXPECT_FALSE(buffer->IsStreamLocked());
  EXPECT_FALSE(buffer->IsStreamDisturbed());
  EXPECT_EQ(nullptr, buffer->GetCachedMetadataForTesting());

  checkpoint.Call(1);
  buffer->StartLoading(FetchDataLoader::CreateLoaderAsString(
                           TextResourceDecoderOptions::CreateUTF8Decode()),
                       client, ASSERT_NO_EXCEPTION);
  checkpoint.Call(2);

  EXPECT_TRUE(buffer->IsStreamLocked());
  EXPECT_TRUE(buffer->IsStreamDisturbed());
}

TEST_F(BodyStreamBufferTest, LoadErroredHandle) {
  V8TestingScope scope;
  Checkpoint checkpoint;
  auto* client = MakeGarbageCollected<MockFetchDataLoaderClient>();

  InSequence s;
  EXPECT_CALL(checkpoint, Call(1));
  EXPECT_CALL(*client, DidFetchDataLoadFailed());
  EXPECT_CALL(checkpoint, Call(2));

  scoped_refptr<BlobDataHandle> cached_metadata = CreateBlob("side data");
  BodyStreamBuffer* buffer = BodyStreamBuffer::Create(
      scope.GetScriptState(),
      BytesConsumer::CreateErrored(BytesConsumer::Error()),
      /*abort_signal=*/nullptr, /*cached_metadata_handler=*/nullptr,
      cached_metadata);

  EXPECT_TRUE(buffer->IsStreamErrored());

  EXPECT_FALSE(buffer->IsStreamLocked());
  EXPECT_FALSE(buffer->IsStreamDisturbed());
  EXPECT_EQ(nullptr, buffer->GetCachedMetadataForTesting());

  checkpoint.Call(1);
  buffer->StartLoading(FetchDataLoader::CreateLoaderAsString(
                           TextResourceDecoderOptions::CreateUTF8Decode()),
                       client, ASSERT_NO_EXCEPTION);
  checkpoint.Call(2);

  EXPECT_TRUE(buffer->IsStreamLocked());
  EXPECT_TRUE(buffer->IsStreamDisturbed());
}

TEST_F(BodyStreamBufferTest, LoaderShouldBeKeptAliveByBodyStreamBuffer) {
  V8TestingScope scope;
  Checkpoint checkpoint;
  auto* client = MakeGarbageCollected<MockFetchDataLoaderClient>();

  InSequence s;
  EXPECT_CALL(checkpoint, Call(1));
  EXPECT_CALL(*client, DidFetchDataLoadedString(String("hello")));
  EXPECT_CALL(checkpoint, Call(2));

  ReplayingBytesConsumer* src = MakeGarbageCollected<ReplayingBytesConsumer>(
      scope.GetDocument().GetTaskRunner(TaskType::kNetworking));
  src->Add(Command(Command::kWait));
  src->Add(Command(Command::kData, "hello"));
  src->Add(Command(Command::kDone));
  Persistent<BodyStreamBuffer> buffer =
      BodyStreamBuffer::Create(scope.GetScriptState(), src, nullptr,
                               /*cached_metadata_handler=*/nullptr);
  buffer->StartLoading(FetchDataLoader::CreateLoaderAsString(
                           TextResourceDecoderOptions::CreateUTF8Decode()),
                       client, ASSERT_NO_EXCEPTION);

  ThreadState::Current()->CollectAllGarbageForTesting();
  checkpoint.Call(1);
  test::RunPendingTasks();
  checkpoint.Call(2);
}

TEST_F(BodyStreamBufferTest, SourceShouldBeCanceledWhenCanceled) {
  V8TestingScope scope;
  ReplayingBytesConsumer* consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(
          scope.GetDocument().GetTaskRunner(TaskType::kNetworking));

  BodyStreamBuffer* buffer =
      BodyStreamBuffer::Create(scope.GetScriptState(), consumer, nullptr,
                               /*cached_metadata_handler=*/nullptr);
  ScriptValue reason(scope.GetIsolate(),
                     V8String(scope.GetIsolate(), "reason"));
  EXPECT_FALSE(consumer->IsCancelled());
  buffer->Cancel(reason.V8Value());
  EXPECT_TRUE(consumer->IsCancelled());
}

TEST_F(BodyStreamBufferTest, NestedPull) {
  V8TestingScope scope;
  ReplayingBytesConsumer* src = MakeGarbageCollected<ReplayingBytesConsumer>(
      scope.GetDocument().GetTaskRunner(TaskType::kNetworking));
  src->Add(Command(Command::kWait));
  src->Add(Command(Command::kData, "hello"));
  src->Add(Command(Command::kError));
  Persistent<BodyStreamBuffer> buffer =
      BodyStreamBuffer::Create(scope.GetScriptState(), src, nullptr,
                               /*cached_metadata_handler=*/nullptr);

  auto result =
      scope.GetScriptState()->GetContext()->Global()->CreateDataProperty(
          scope.GetScriptState()->GetContext(),
          V8String(scope.GetIsolate(), "stream"),
          ToV8Traits<ReadableStream>::ToV8(scope.GetScriptState(),
                                           buffer->Stream()));

  ASSERT_TRUE(result.IsJust());
  ASSERT_TRUE(result.FromJust());

  ScriptValue stream = EvalWithPrintingError(scope.GetScriptState(),
                                             "reader = stream.getReader();");
  ASSERT_FALSE(stream.IsEmpty());

  EvalWithPrintingError(scope.GetScriptState(), "reader.read();");
  EvalWithPrintingError(scope.GetScriptState(), "reader.read();");

  test::RunPendingTasks();
  scope.PerformMicrotaskCheckpoint();
}

TEST_F(BodyStreamBufferTest, NullAbortSignalIsNotAborted) {
  V8TestingScope scope;
  // This BytesConsumer is not drainable.
  BytesConsumer* src = MakeGarbageCollected<ReplayingBytesConsumer>(
      scope.GetDocument().GetTaskRunner(TaskType::kNetworking));
  BodyStreamBuffer* buffer =
      BodyStreamBuffer::Create(scope.GetScriptState(), src, nullptr,
                               /*cached_metadata_handler=*/nullptr);

  EXPECT_FALSE(buffer->IsAborted());
}

TEST_F(BodyStreamBufferTest, AbortSignalMakesAborted) {
  V8TestingScope scope;
  // This BytesConsumer is not drainable.
  BytesConsumer* src = MakeGarbageCollected<ReplayingBytesConsumer>(
      scope.GetDocument().GetTaskRunner(TaskType::kNetworking));
  auto* controller = AbortController::Create(scope.GetScriptState());
  BodyStreamBuffer* buffer = BodyStreamBuffer::Create(
      scope.GetScriptState(), src, controller->signal(),
      /*cached_metadata_handler=*/nullptr);

  EXPECT_FALSE(buffer->IsAborted());
  controller->abort(scope.GetScriptState());
  EXPECT_TRUE(buffer->IsAborted());
}

TEST_F(BodyStreamBufferTest,
       AbortBeforeStartLoadingCallsDataLoaderClientAbort) {
  V8TestingScope scope;
  Checkpoint checkpoint;
  MockFetchDataLoader* loader = MockFetchDataLoader::Create();
  auto* client = MakeGarbageCollected<MockFetchDataLoaderClient>();
  auto* src = MakeGarbageCollected<BytesConsumerTestUtil::MockBytesConsumer>();

  EXPECT_CALL(*loader, Start(_, _)).Times(0);

  InSequence s;
  EXPECT_CALL(*src, SetClient(_));
  EXPECT_CALL(*src, GetPublicState())
      .WillOnce(Return(BytesConsumer::PublicState::kReadableOrWaiting));

  EXPECT_CALL(checkpoint, Call(1));
  EXPECT_CALL(*src, Cancel());

  EXPECT_CALL(checkpoint, Call(2));
  EXPECT_CALL(*client, Abort(_));

  EXPECT_CALL(checkpoint, Call(3));

  auto* controller = AbortController::Create(scope.GetScriptState());
  BodyStreamBuffer* buffer = BodyStreamBuffer::Create(
      scope.GetScriptState(), src, controller->signal(),
      /*cached_metadata_handler=*/nullptr);

  checkpoint.Call(1);
  controller->abort(scope.GetScriptState());

  checkpoint.Call(2);
  buffer->StartLoading(loader, client, ASSERT_NO_EXCEPTION);

  checkpoint.Call(3);
}

TEST_F(BodyStreamBufferTest, AbortAfterStartLoadingCallsDataLoaderClientAbort) {
  V8TestingScope scope;
  Checkpoint checkpoint;
  MockFetchDataLoader* loader = MockFetchDataLoader::Create();
  auto* client = MakeGarbageCollected<MockFetchDataLoaderClient>();
  auto* src = MakeGarbageCollected<BytesConsumerTestUtil::MockBytesConsumer>();

  InSequence s;
  EXPECT_CALL(*src, SetClient(_));
  EXPECT_CALL(*src, GetPublicState())
      .WillOnce(Return(BytesConsumer::PublicState::kReadableOrWaiting));

  EXPECT_CALL(checkpoint, Call(1));
  EXPECT_CALL(*src, ClearClient());
  EXPECT_CALL(*loader, Start(_, _));

  EXPECT_CALL(checkpoint, Call(2));
  EXPECT_CALL(*client, Abort(_));

  EXPECT_CALL(checkpoint, Call(3));

  auto* controller = AbortController::Create(scope.GetScriptState());
  BodyStreamBuffer* buffer = BodyStreamBuffer::Create(
      scope.GetScriptState(), src, controller->signal(),
      /*cached_metadata_handler=*/nullptr);

  checkpoint.Call(1);
  buffer->StartLoading(loader, client, ASSERT_NO_EXCEPTION);

  checkpoint.Call(2);
  controller->abort(scope.GetScriptState());

  checkpoint.Call(3);
}

TEST_F(BodyStreamBufferTest,
       AsyncAbortAfterStartLoadingCallsDataLoaderClientAbort) {
  V8TestingScope scope;
  Checkpoint checkpoint;
  MockFetchDataLoader* loader = MockFetchDataLoader::Create();
  auto* client = MakeGarbageCollected<MockFetchDataLoaderClient>();
  auto* src = MakeGarbageCollected<BytesConsumerTestUtil::MockBytesConsumer>();

  InSequence s;
  EXPECT_CALL(*src, SetClient(_));
  EXPECT_CALL(*src, GetPublicState())
      .WillOnce(Return(BytesConsumer::PublicState::kReadableOrWaiting));

  EXPECT_CALL(checkpoint, Call(1));
  EXPECT_CALL(*src, ClearClient());
  EXPECT_CALL(*loader, Start(_, _));

  EXPECT_CALL(checkpoint, Call(2));
  EXPECT_CALL(*client, Abort(_));

  EXPECT_CALL(checkpoint, Call(3));

  auto* controller = AbortController::Create(scope.GetScriptState());
  BodyStreamBuffer* buffer = BodyStreamBuffer::Create(
      scope.GetScriptState(), src, controller->signal(),
      /*cached_metadata_handler=*/nullptr);

  checkpoint.Call(1);
  buffer->StartLoading(loader, client, ASSERT_NO_EXCEPTION);
  test::RunPendingTasks();

  checkpoint.Call(2);
  controller->abort(scope.GetScriptState());

  checkpoint.Call(3);
}

TEST_F(BodyStreamBufferTest, CachedMetadataHandler) {
  V8TestingScope scope;
  Persistent<BodyStreamBuffer> buffer;
  WeakPersistent<CachedMetadataHandler> weak_handler;
  {
    BytesConsumer* src = MakeGarbageCollected<ReplayingBytesConsumer>(
        scope.GetDocument().GetTaskRunner(TaskType::kNetworking));
    auto* handler = MakeGarbageCollected<ScriptCachedMetadataHandler>(
        TextEncoding(), nullptr);
    weak_handler = handler;
    buffer = BodyStreamBuffer::Create(scope.GetScriptState(), src,
                                      /*abort_signal=*/nullptr, handler);

    EXPECT_EQ(handler, buffer->GetCachedMetadataHandler());
    EXPECT_NE(weak_handler.Get(), nullptr);

    buffer->CloseAndLockAndDisturb(ASSERT_NO_EXCEPTION);
  }

  ThreadState::Current()->CollectAllGarbageForTesting();

  EXPECT_EQ(weak_handler.Get(), nullptr);
}

TEST_F(BodyStreamBufferTest, CachedMetadataHandlerAndTee) {
  V8TestingScope scope;
  BytesConsumer* src = MakeGarbageCollected<ReplayingBytesConsumer>(
      scope.GetDocument().GetTaskRunner(TaskType::kNetworking));
  auto* handler = MakeGarbageCollected<ScriptCachedMetadataHandler>(
      TextEncoding(), nullptr);
  auto* buffer = BodyStreamBuffer::Create(scope.GetScriptState(), src,
                                          /*abort_signal=*/nullptr, handler);

  EXPECT_EQ(handler, buffer->GetCachedMetadataHandler());

  BodyStreamBuffer* dest1 = nullptr;
  BodyStreamBuffer* dest2 = nullptr;
  buffer->Tee(&dest1, &dest2, ASSERT_NO_EXCEPTION);

  EXPECT_EQ(dest1->GetCachedMetadataHandler(), handler);
  EXPECT_EQ(dest2->GetCachedMetadataHandler(), handler);
}

TEST_F(BodyStreamBufferTest,
       CachedMetadataHandlerAndTeeForBufferMadeFromStream) {
  V8TestingScope scope;
  auto* handler = MakeGarbageCollected<ScriptCachedMetadataHandler>(
      TextEncoding(), nullptr);
  auto* stream =
      ReadableStream::Create(scope.GetScriptState(), ASSERT_NO_EXCEPTION);
  auto* buffer = MakeGarbageCollected<BodyStreamBuffer>(scope.GetScriptState(),
                                                        stream, handler);

  EXPECT_EQ(handler, buffer->GetCachedMetadataHandler());

  BodyStreamBuffer* dest1 = nullptr;
  BodyStreamBuffer* dest2 = nullptr;
  buffer->Tee(&dest1, &dest2, ASSERT_NO_EXCEPTION);

  EXPECT_EQ(dest1->GetCachedMetadataHandler(), handler);
  EXPECT_EQ(dest2->GetCachedMetadataHandler(), handler);
}

TEST_F(BodyStreamBufferTest, TakeCachedMetadata) {
  V8TestingScope scope;
  scoped_refptr<BlobDataHandle> blob_data_handle = CreateBlob("hello");
  scoped_refptr<BlobDataHandle> cached_metadata = CreateBlob("side data");
  BodyStreamBuffer* buffer = BodyStreamBuffer::Create(
      scope.GetScriptState(),
      MakeGarbageCollected<BlobBytesConsumer>(scope.GetExecutionContext(),
                                              blob_data_handle),
      /*abort_signal=*/nullptr, /*cached_metadata_handler=*/nullptr,
      cached_metadata);

  EXPECT_EQ(cached_metadata, buffer->GetCachedMetadataForTesting());
  EXPECT_EQ(cached_metadata, buffer->TakeCachedMetadata());
  EXPECT_EQ(nullptr, buffer->GetCachedMetadataForTesting());
  EXPECT_EQ(nullptr, buffer->TakeCachedMetadata());
}

TEST_F(BodyStreamBufferTest, KeptAliveWhileLoading) {
  V8TestingScope scope;
  auto* isolate = scope.GetIsolate();

  WeakPersistent<BodyStreamBuffer> buffer;
  WeakPersistent<ReplayingBytesConsumer> src;
  {
    v8::HandleScope handle_scope(isolate);
    auto* client = MakeGarbageCollected<MockFetchDataLoaderClient>();

    src = MakeGarbageCollected<ReplayingBytesConsumer>(
        scope.GetDocument().GetTaskRunner(TaskType::kNetworking));
    src->Add(Command(Command::kWait));
    src->Add(Command(Command::kData, "hello"));

    buffer = BodyStreamBuffer::Create(scope.GetScriptState(), src,
                                      /*signal=*/nullptr,
                                      /*cached_metadata_handler=*/nullptr);
    buffer->StartLoading(FetchDataLoader::CreateLoaderAsArrayBuffer(), client,
                         ASSERT_NO_EXCEPTION);
  }
  test::RunPendingTasks();

  // The BodyStreamBuffer is kept alive while loading due to a SelfKeepAlive.
  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_NE(nullptr, buffer);

  // Allow it to finish which clears the SelfKeepAlive and makes it collectable.
  src->Add(Command(Command::kDone));
  src->TriggerOnStateChange();
  test::RunPendingTasks();

  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_EQ(nullptr, buffer);
}

TEST_F(BodyStreamBufferTest, ReadDeferredWhileFrozen) {
  ScopedBackForwardCacheForTest bfcache(true);
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  auto* src = MakeGarbageCollected<ReplayingBytesConsumer>(
      scope.GetDocument().GetTaskRunner(TaskType::kNetworkingUnfreezable));
  src->Add(Command(Command::kWait));
  src->Add(Command(Command::kDataAndDone, "hello"));

  BodyStreamBuffer* buffer =
      BodyStreamBuffer::Create(script_state, src, /*signal=*/nullptr,
                               /*cached_metadata_handler=*/nullptr);
  ReadableStreamDefaultReader* reader =
      buffer->Stream()->GetDefaultReaderForTesting(script_state,
                                                   ASSERT_NO_EXCEPTION);
  auto promise = reader->read(script_state, ASSERT_NO_EXCEPTION);
  // Run microtasks so the stream starts and pulls from `src`, scheduling its
  // unfreezable wakeup task before the page freezes.
  scope.PerformMicrotaskCheckpoint();
  scope.GetPage().GetPageScheduler()->SetPageVisible(false);
  scope.GetPage().GetPageScheduler()->SetPageFrozen(true);

  // Flush pending tasks to verify nothing runs while the page is frozen.
  test::RunPendingTasks();
  scope.PerformMicrotaskCheckpoint();

  EXPECT_FALSE(src->IsCommandsEmpty());
  EXPECT_TRUE(buffer->IsStreamReadable());
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());
}

TEST_F(BodyStreamBufferTest, ReadFulfilledAfterUnfreeze) {
  ScopedBackForwardCacheForTest bfcache(true);
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  auto* src = MakeGarbageCollected<ReplayingBytesConsumer>(
      scope.GetDocument().GetTaskRunner(TaskType::kNetworkingUnfreezable));
  src->Add(Command(Command::kWait));
  src->Add(Command(Command::kData, "hello"));
  src->Add(Command(Command::kDone));

  BodyStreamBuffer* buffer =
      BodyStreamBuffer::Create(script_state, src, /*signal=*/nullptr,
                               /*cached_metadata_handler=*/nullptr);
  ReadableStreamDefaultReader* reader =
      buffer->Stream()->GetDefaultReaderForTesting(script_state,
                                                   ASSERT_NO_EXCEPTION);
  auto promise = reader->read(script_state, ASSERT_NO_EXCEPTION);
  scope.PerformMicrotaskCheckpoint();
  scope.GetPage().GetPageScheduler()->SetPageVisible(false);
  scope.GetPage().GetPageScheduler()->SetPageFrozen(true);
  // Flush pending tasks while frozen so OnStateChange() is deferred without
  // settling the read.
  test::RunPendingTasks();

  scope.GetPage().GetPageScheduler()->SetPageFrozen(false);
  scope.GetPage().GetPageScheduler()->SetPageVisible(true);
  ScriptPromiseTester tester(script_state, promise);
  tester.WaitUntilSettled();

  EXPECT_TRUE(tester.IsFulfilled());
  EXPECT_EQ("hello", UnpackReadChunkAsString(script_state, tester.Value()));
}

TEST_F(BodyStreamBufferTest, CloseDeferredWhileFrozen) {
  ScopedBackForwardCacheForTest bfcache(true);
  V8TestingScope scope;
  auto* src = MakeGarbageCollected<BytesConsumerTestUtil::MockBytesConsumer>();
  InSequence s;
  EXPECT_CALL(*src, SetClient(_));
  EXPECT_CALL(*src, GetPublicState())
      .WillOnce(Return(BytesConsumer::PublicState::kReadableOrWaiting));
  // Teardown cancels the still-active consumer when the test scope exits.
  EXPECT_CALL(*src, Cancel());

  BodyStreamBuffer* buffer =
      BodyStreamBuffer::Create(scope.GetScriptState(), src, /*signal=*/nullptr,
                               /*cached_metadata_handler=*/nullptr);
  scope.GetPage().GetPageScheduler()->SetPageVisible(false);
  scope.GetPage().GetPageScheduler()->SetPageFrozen(true);

  buffer->OnStateChange();
  // Flush pending tasks to verify the deferred close does not run while frozen.
  test::RunPendingTasks();

  EXPECT_TRUE(buffer->IsStreamReadable());
  EXPECT_FALSE(buffer->IsStreamClosed());
}

TEST_F(BodyStreamBufferTest, CloseCoalescedAndProcessedAfterUnfreeze) {
  ScopedBackForwardCacheForTest bfcache(true);
  V8TestingScope scope;
  Checkpoint checkpoint;
  auto* src = MakeGarbageCollected<BytesConsumerTestUtil::MockBytesConsumer>();
  InSequence s;
  EXPECT_CALL(*src, SetClient(_));
  EXPECT_CALL(*src, GetPublicState())
      .WillOnce(Return(BytesConsumer::PublicState::kReadableOrWaiting));
  EXPECT_CALL(checkpoint, Call(1));
  EXPECT_CALL(*src, GetPublicState())
      .WillOnce(Return(BytesConsumer::PublicState::kClosed));
  EXPECT_CALL(*src, Cancel());

  BodyStreamBuffer* buffer =
      BodyStreamBuffer::Create(scope.GetScriptState(), src, /*signal=*/nullptr,
                               /*cached_metadata_handler=*/nullptr);
  scope.GetPage().GetPageScheduler()->SetPageVisible(false);
  scope.GetPage().GetPageScheduler()->SetPageFrozen(true);
  buffer->OnStateChange();
  buffer->OnStateChange();
  // Flush pending tasks to verify neither notification runs while frozen.
  test::RunPendingTasks();

  checkpoint.Call(1);
  scope.GetPage().GetPageScheduler()->SetPageFrozen(false);
  scope.GetPage().GetPageScheduler()->SetPageVisible(true);

  EXPECT_TRUE(base::test::RunUntil([&] { return buffer->IsStreamClosed(); }));
}

TEST_F(BodyStreamBufferTest, ErrorProcessedAfterUnfreeze) {
  ScopedBackForwardCacheForTest bfcache(true);
  V8TestingScope scope;
  Checkpoint checkpoint;
  auto* src = MakeGarbageCollected<BytesConsumerTestUtil::MockBytesConsumer>();
  InSequence s;
  EXPECT_CALL(*src, SetClient(_));
  EXPECT_CALL(*src, GetPublicState())
      .WillOnce(Return(BytesConsumer::PublicState::kReadableOrWaiting));
  EXPECT_CALL(checkpoint, Call(1));
  EXPECT_CALL(*src, GetPublicState())
      .WillOnce(Return(BytesConsumer::PublicState::kErrored));
  EXPECT_CALL(*src, Cancel());

  BodyStreamBuffer* buffer =
      BodyStreamBuffer::Create(scope.GetScriptState(), src, /*signal=*/nullptr,
                               /*cached_metadata_handler=*/nullptr);
  scope.GetPage().GetPageScheduler()->SetPageVisible(false);
  scope.GetPage().GetPageScheduler()->SetPageFrozen(true);
  buffer->OnStateChange();
  // Flush pending tasks to verify the error is not processed while frozen.
  test::RunPendingTasks();

  checkpoint.Call(1);
  scope.GetPage().GetPageScheduler()->SetPageFrozen(false);
  scope.GetPage().GetPageScheduler()->SetPageVisible(true);

  EXPECT_TRUE(base::test::RunUntil([&] { return buffer->IsStreamErrored(); }));
}

TEST_F(BodyStreamBufferTest, ReadDeferredWhilePaused) {
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  // Use the default task runner because TaskType::kNetworkingUnfreezable is
  // pausable on main-thread frames, whereas it is unpausable on workers.
  auto* src = MakeGarbageCollected<ReplayingBytesConsumer>(
      base::SingleThreadTaskRunner::GetCurrentDefault());
  src->Add(Command(Command::kWait));
  src->Add(Command(Command::kDataAndDone, "hello"));

  BodyStreamBuffer* buffer =
      BodyStreamBuffer::Create(script_state, src, /*signal=*/nullptr,
                               /*cached_metadata_handler=*/nullptr);
  ReadableStreamDefaultReader* reader =
      buffer->Stream()->GetDefaultReaderForTesting(script_state,
                                                   ASSERT_NO_EXCEPTION);
  auto promise = reader->read(script_state, ASSERT_NO_EXCEPTION);
  scope.PerformMicrotaskCheckpoint();
  scope.GetPage().SetPaused(true);

  // Flush pending tasks to verify nothing runs while the page is paused.
  test::RunPendingTasks();
  scope.PerformMicrotaskCheckpoint();

  EXPECT_FALSE(src->IsCommandsEmpty());
  EXPECT_TRUE(buffer->IsStreamReadable());
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());
}

TEST_F(BodyStreamBufferTest, ReadFulfilledAfterUnpause) {
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  auto* src = MakeGarbageCollected<ReplayingBytesConsumer>(
      base::SingleThreadTaskRunner::GetCurrentDefault());
  src->Add(Command(Command::kWait));
  src->Add(Command(Command::kData, "hello"));
  src->Add(Command(Command::kDone));

  BodyStreamBuffer* buffer =
      BodyStreamBuffer::Create(script_state, src, /*signal=*/nullptr,
                               /*cached_metadata_handler=*/nullptr);
  ReadableStreamDefaultReader* reader =
      buffer->Stream()->GetDefaultReaderForTesting(script_state,
                                                   ASSERT_NO_EXCEPTION);
  auto promise = reader->read(script_state, ASSERT_NO_EXCEPTION);
  scope.PerformMicrotaskCheckpoint();
  scope.GetPage().SetPaused(true);
  // Flush pending tasks while paused so OnStateChange() is deferred without
  // settling the read.
  test::RunPendingTasks();

  scope.GetPage().SetPaused(false);
  ScriptPromiseTester tester(script_state, promise);
  tester.WaitUntilSettled();

  EXPECT_TRUE(tester.IsFulfilled());
  EXPECT_EQ("hello", UnpackReadChunkAsString(script_state, tester.Value()));
}

TEST_F(BodyStreamBufferTest, DeferredStateChangeSurvivesGCWhileFrozen) {
  ScopedBackForwardCacheForTest bfcache(true);
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  Persistent<BytesConsumerTestUtil::MockBytesConsumer> src =
      MakeGarbageCollected<BytesConsumerTestUtil::MockBytesConsumer>();
  InSequence s;
  EXPECT_CALL(*src, SetClient(_));
  EXPECT_CALL(*src, GetPublicState())
      .WillOnce(Return(BytesConsumer::PublicState::kReadableOrWaiting));
  EXPECT_CALL(*src, GetPublicState())
      .WillOnce(Return(BytesConsumer::PublicState::kClosed));
  EXPECT_CALL(*src, Cancel());

  WeakPersistent<BodyStreamBuffer> weak_buffer;
  std::optional<ScriptPromiseTester> closed_tester;
  {
    v8::HandleScope handle_scope(scope.GetIsolate());
    BodyStreamBuffer* buffer =
        BodyStreamBuffer::Create(script_state, src, /*signal=*/nullptr,
                                 /*cached_metadata_handler=*/nullptr);
    weak_buffer = buffer;
    // Observe closed() without calling read() so ReadableStreamDefaultReader
    // does not report HasPendingActivity() and only the deferred task keeps
    // `buffer` alive across GC.
    ReadableStreamDefaultReader* reader =
        buffer->Stream()->GetDefaultReaderForTesting(script_state,
                                                     ASSERT_NO_EXCEPTION);
    closed_tester.emplace(script_state, reader->closed(script_state));
    scope.PerformMicrotaskCheckpoint();
    scope.GetPage().GetPageScheduler()->SetPageVisible(false);
    scope.GetPage().GetPageScheduler()->SetPageFrozen(true);
    buffer->OnStateChange();
  }
  // Flush pending tasks to verify the deferred task stays queued while frozen.
  test::RunPendingTasks();
  ThreadState::Current()->CollectAllGarbageForTesting();
  ASSERT_NE(nullptr, weak_buffer);

  scope.GetPage().GetPageScheduler()->SetPageFrozen(false);
  scope.GetPage().GetPageScheduler()->SetPageVisible(true);
  closed_tester->WaitUntilSettled();
  EXPECT_TRUE(closed_tester->IsFulfilled());

  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_EQ(nullptr, weak_buffer);
}

TEST_F(BodyStreamBufferTest,
       DeferredStateChangeReleasedOnContextDestroyedWhileFrozen) {
  ScopedBackForwardCacheForTest bfcache(true);
  V8TestingScope scope;
  Persistent<BytesConsumerTestUtil::MockBytesConsumer> src =
      MakeGarbageCollected<BytesConsumerTestUtil::MockBytesConsumer>();
  InSequence s;
  EXPECT_CALL(*src, SetClient(_));
  EXPECT_CALL(*src, GetPublicState())
      .WillOnce(Return(BytesConsumer::PublicState::kReadableOrWaiting));
  EXPECT_CALL(*src, Cancel());

  WeakPersistent<BodyStreamBuffer> weak_buffer;
  {
    v8::HandleScope handle_scope(scope.GetIsolate());
    BodyStreamBuffer* buffer =
        BodyStreamBuffer::Create(scope.GetScriptState(), src,
                                 /*signal=*/nullptr,
                                 /*cached_metadata_handler=*/nullptr);
    weak_buffer = buffer;
    scope.GetPage().GetPageScheduler()->SetPageVisible(false);
    scope.GetPage().GetPageScheduler()->SetPageFrozen(true);
    buffer->OnStateChange();
  }
  // Flush pending tasks to verify the deferred task stays queued while frozen.
  test::RunPendingTasks();

  scope.GetExecutionContext()->NotifyContextDestroyed();
  ThreadState::Current()->CollectAllGarbageForTesting();

  EXPECT_EQ(nullptr, weak_buffer);
}

}  // namespace

}  // namespace blink
