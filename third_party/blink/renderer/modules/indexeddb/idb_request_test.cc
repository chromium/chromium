/*
 * Copyright (C) 2012 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/modules/indexeddb/idb_request.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/indexeddb/indexeddb.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/public/platform/web_url.h"
#include "third_party/blink/public/platform/web_url_response.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_idb_request_ready_state.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/testing/null_execution_context.h"
#include "third_party/blink/renderer/modules/indexeddb/idb_database.h"
#include "third_party/blink/renderer/modules/indexeddb/idb_factory.h"
#include "third_party/blink/renderer/modules/indexeddb/idb_factory_client.h"
#include "third_party/blink/renderer/modules/indexeddb/idb_key.h"
#include "third_party/blink/renderer/modules/indexeddb/idb_key_path.h"
#include "third_party/blink/renderer/modules/indexeddb/idb_metadata.h"
#include "third_party/blink/renderer/modules/indexeddb/idb_object_store.h"
#include "third_party/blink/renderer/modules/indexeddb/idb_open_db_request.h"
#include "third_party/blink/renderer/modules/indexeddb/idb_record_array.h"
#include "third_party/blink/renderer/modules/indexeddb/idb_request_queue_item.h"
#include "third_party/blink/renderer/modules/indexeddb/idb_test_helper.h"
#include "third_party/blink/renderer/modules/indexeddb/idb_transaction.h"
#include "third_party/blink/renderer/modules/indexeddb/idb_value.h"
#include "third_party/blink/renderer/modules/indexeddb/idb_value_wrapping.h"
#include "third_party/blink/renderer/modules/indexeddb/mock_idb_database.h"
#include "third_party/blink/renderer/modules/indexeddb/mock_idb_transaction.h"
#include "third_party/blink/renderer/modules/indexeddb/shared_idb_database_connection.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/blob/testing/fake_blob_registry.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_loader_mock_factory.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "v8/include/v8.h"

namespace blink {
namespace {
using testing::_;
// Creates a new `ArrayBuffer` initialized to `array_buffer_bytes`.
v8::Local<v8::ArrayBuffer> CreateArrayBuffer(
    v8::Isolate* isolate,
    base::span<const uint8_t> array_buffer_bytes) {
  v8::Local<v8::ArrayBuffer> array_buffer =
      v8::ArrayBuffer::New(isolate, array_buffer_bytes.size());
  base::span(array_buffer->GetBackingStore()->ByteSpan())
      .copy_from(array_buffer_bytes);
  return array_buffer;
}

// Creates a `IDBReturnValuePtr` for `v8_value` wrapped in a `Blob`.
mojom::blink::IDBReturnValuePtr CreateIDBReturnValuePtrWithBlob(
    v8::Isolate* isolate,
    v8::Local<v8::Value> v8_value) {
  NonThrowableExceptionState non_throwable_exception_state;
  IDBValueWrapper wrapper(
      isolate, v8_value, SerializedScriptValue::SerializeOptions::kSerialize,
      non_throwable_exception_state, /*backend_uses_sqlite=*/false);
  wrapper.set_wrapping_threshold_for_test(0);
  wrapper.DoneCloning();

  mojom::blink::IDBReturnValuePtr idb_return_value =
      mojom::blink::IDBReturnValue::New();
  idb_return_value->value = std::move(wrapper).Build();

  idb_return_value->primary_key = IDBKey::CreateNone();
  return idb_return_value;
}

// Creates an `IDBValue` for `v8_value` serialized.
std::unique_ptr<IDBValue> CreateIDBValueWithV8Value(
    v8::Isolate* isolate,
    v8::Local<v8::Value> v8_value) {
  NonThrowableExceptionState non_throwable_exception_state;
  IDBValueWrapper wrapper(
      isolate, v8_value, SerializedScriptValue::SerializeOptions::kSerialize,
      non_throwable_exception_state, /*backend_uses_sqlite=*/false);
  wrapper.DoneCloning();
  return std::move(wrapper).Build();
}

// Generates a batch of records to stream for a get all request.  Use the bool
// parameters to configure which parts of the record should remain empty.  For
// example, `getAll()` should only generate values, leaving the primary keys and
// index keys empty.
Vector<mojom::blink::IDBRecordPtr> GenerateGetAllResults(
    wtf_size_t result_count,
    bool generate_primary_key,
    bool generate_value,
    bool generate_index_key) {
  static int next_id = 0;

  Vector<mojom::blink::IDBRecordPtr> result_records;
  for (wtf_size_t i = 0; i < result_count; ++i) {
    ++next_id;

    std::optional<std::unique_ptr<IDBKey>> primary_key;
    if (generate_primary_key) {
      primary_key =
          IDBKey::CreateString(u"primary_key_" + String::Number(next_id));
    }

    mojom::blink::IDBReturnValuePtr return_value;
    if (generate_value) {
      String value_string = u"value_" + String::Number(next_id);
      Vector<uint8_t> value_bytes(value_string.Utf8());
      return_value = mojom::blink::IDBReturnValue::New();
      (return_value->value = std::make_unique<IDBValue>())
          ->SetData(std::move(value_bytes));
      return_value->primary_key = IDBKey::CreateNone();
    }

    std::optional<std::unique_ptr<IDBKey>> index_key;
    if (generate_index_key) {
      index_key = IDBKey::CreateString(u"index_key_" + String::Number(next_id));
    }

    result_records.push_back(mojom::blink::IDBRecord::New(
        std::move(primary_key), std::move(return_value), std::move(index_key)));
  }
  return result_records;
}

// Converts batches of get all results to an `IDBRecordArray`.  Test may use
// this to generate the expected results for a get all request.
IDBRecordArray ToIDBRecordArray(
    const Vector<Vector<mojom::blink::IDBRecordPtr>>& get_all_results) {
  IDBRecordArray record_array;
  for (const Vector<mojom::blink::IDBRecordPtr>& records : get_all_results) {
    for (const mojom::blink::IDBRecordPtr& record : records) {
      if (record->primary_key) {
        record_array.primary_keys.push_back(
            IDBKey::Clone(record->primary_key->get()));
      }

      if (record->return_value) {
        mojom::blink::IDBReturnValuePtr& idb_return_value =
            record->return_value;
        Vector<uint8_t> expected_value_bytes(idb_return_value->value->Data());
        std::unique_ptr<IDBValue> expected_value = std::make_unique<IDBValue>();
        expected_value->SetData(std::move(expected_value_bytes));

        // Copy the injected primary key when it exists.
        if (idb_return_value->primary_key->IsValid()) {
          expected_value->SetInjectedPrimaryKey(
              IDBKey::Clone(idb_return_value->primary_key.get()),
              idb_return_value->key_path);
        }

        record_array.values.push_back(std::move(expected_value));
      }

      if (record->index_key) {
        record_array.index_keys.push_back(
            IDBKey::Clone(record->index_key->get()));
      }
    }
  }
  return record_array;
}

void ExpectEqualsIDBKeyArray(
    const Vector<std::unique_ptr<IDBKey>>& actual_keys,
    const Vector<std::unique_ptr<IDBKey>>& expected_keys) {
  ASSERT_EQ(actual_keys.size(), expected_keys.size());

  for (wtf_size_t i = 0; i < expected_keys.size(); ++i) {
    ASSERT_NE(actual_keys[i], nullptr);
    EXPECT_TRUE(actual_keys[i]->IsEqual(expected_keys[i].get()));
  }
}

void ExpectEqualsIDBValueArray(
    const Vector<std::unique_ptr<IDBValue>>& actual_values,
    const Vector<std::unique_ptr<IDBValue>>& expected_values) {
  ASSERT_EQ(actual_values.size(), expected_values.size());

  for (wtf_size_t i = 0; i < expected_values.size(); ++i) {
    ASSERT_NE(actual_values[i], nullptr);
    EXPECT_EQ(actual_values[i]->Data(), expected_values[i]->Data());

    // Compare the injected primary key when it exists.
    if (expected_values[i]->PrimaryKey()) {
      ASSERT_NE(actual_values[i]->PrimaryKey(), nullptr);
      EXPECT_TRUE(actual_values[i]->PrimaryKey()->IsEqual(
          expected_values[i]->PrimaryKey()));
    } else {
      EXPECT_EQ(actual_values[i]->PrimaryKey(), nullptr);
    }
    EXPECT_EQ(actual_values[i]->KeyPath(), expected_values[i]->KeyPath());
  }
}

void ExpectEqualsGetAllResults(const IDBAny* actual_result,
                               mojom::blink::IDBGetAllResultType expected_type,
                               IDBRecordArray expected_records) {
  ASSERT_NE(actual_result, nullptr);

  switch (expected_type) {
    // Verify `getAllKeys()`.
    case mojom::blink::IDBGetAllResultType::Keys: {
      ASSERT_EQ(actual_result->GetType(), IDBAny::Type::kKeyType);
      const IDBKey* actual_key_result = actual_result->Key();

      ASSERT_NE(actual_key_result, nullptr);
      ASSERT_EQ(actual_key_result->GetType(), mojom::blink::IDBKeyType::Array);

      const Vector<std::unique_ptr<IDBKey>>& actual_keys =
          actual_key_result->Array();

      ASSERT_NO_FATAL_FAILURE(
          ExpectEqualsIDBKeyArray(actual_keys, expected_records.primary_keys));
      break;
    }

    // Verify `getAll()`.
    case mojom::blink::IDBGetAllResultType::Values: {
      ASSERT_EQ(actual_result->GetType(), IDBAny::Type::kIDBValueArrayType);
      const Vector<std::unique_ptr<IDBValue>>& actual_values =
          actual_result->Values();

      ASSERT_NO_FATAL_FAILURE(
          ExpectEqualsIDBValueArray(actual_values, expected_records.values));
      break;
    }

    // Verify `getAllRecords()`.
    case mojom::blink::IDBGetAllResultType::Records: {
      ASSERT_EQ(actual_result->GetType(), IDBAny::Type::kIDBRecordArrayType);
      const IDBRecordArray& actual_records = actual_result->Records();

      ASSERT_NO_FATAL_FAILURE(ExpectEqualsIDBKeyArray(
          actual_records.primary_keys, expected_records.primary_keys));

      ASSERT_NO_FATAL_FAILURE(ExpectEqualsIDBValueArray(
          actual_records.values, expected_records.values));

      ASSERT_NO_FATAL_FAILURE(ExpectEqualsIDBKeyArray(
          actual_records.index_keys, expected_records.index_keys));
      break;
    }
  }
}

class CallbackEventListener : public NativeEventListener {
 public:
  explicit CallbackEventListener(base::OnceClosure callback)
      : callback_(std::move(callback)) {}

  void Invoke(ExecutionContext*, Event*) override {
    if (callback_) {
      std::move(callback_).Run();
    }
  }

 private:
  base::OnceClosure callback_;
};

}  // namespace

class BackendDatabaseWithMockedClose
    : public testing::StrictMock<mojom::blink::IDBDatabase> {
 public:
  explicit BackendDatabaseWithMockedClose(
      mojo::PendingAssociatedReceiver<mojom::blink::IDBDatabase>
          pending_receiver)
      : receiver_(this, std::move(pending_receiver)) {
    receiver_.set_disconnect_handler(
        BindOnce(&BackendDatabaseWithMockedClose::DatabaseDestroyed,
                 base::Unretained(this)));
  }

  void DatabaseDestroyed() { destroyed_ = true; }

  MOCK_METHOD0(Close, void());

  bool destroyed() { return destroyed_; }

 private:
  bool destroyed_ = false;
  mojo::AssociatedReceiver<mojom::blink::IDBDatabase> receiver_;
};

// TODO(crbug.com/1510052): Many of these tests depend on a microtask running
// to satisfy the expected mock behavior, which we wait for with
// RunPendingTasks. We should make this less hacky.
class IDBRequestTest : public testing::Test {
 protected:
  void SetUp() override {
    url_loader_mock_factory_ = URLLoaderMockFactory::GetSingletonInstance();
    WebURLResponse response;
    response.SetCurrentRequestUrl(KURL("blob:"));
    url_loader_mock_factory_->RegisterURLProtocol(WebString("blob"), response,
                                                  "");
  }

  void TearDown() override {
    url_loader_mock_factory_->UnregisterAllURLsAndClearMemoryCache();
  }

  void BuildTransaction(V8TestingScope& scope,
                        MockIDBDatabase& mock_database,
                        MockIDBTransaction& mock_transaction_remote) {
    auto* execution_context = scope.GetExecutionContext();

    db_ = MakeGarbageCollected<IDBDatabase>(
        execution_context, mojo::NullAssociatedReceiver(),
        mock_database.BindNewEndpointAndPassDedicatedRemote(), /*priority=*/0);

    IDBTransaction::TransactionMojoRemote transaction_remote(execution_context);
    mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction> receiver =
        transaction_remote.BindNewEndpointAndPassReceiver(
            blink::scheduler::GetSingleThreadTaskRunnerForTesting());
    receiver.EnableUnassociatedUsage();
    mock_transaction_remote.Bind(std::move(receiver));

    HashSet<String> transaction_scope = {"store"};
    transaction_ = IDBTransaction::CreateNonVersionChange(
        scope.GetScriptState(), std::move(transaction_remote), kTransactionId,
        transaction_scope, mojom::IDBTransactionMode::ReadOnly,
        mojom::IDBTransactionDurability::Relaxed, db_.Get());

    IDBKeyPath store_key_path("primaryKey");
    scoped_refptr<IDBObjectStoreMetadata> store_metadata = base::AdoptRef(
        new IDBObjectStoreMetadata("store", kStoreId, store_key_path, true));
    store_ = MakeGarbageCollected<IDBObjectStore>(store_metadata, transaction_);
  }

  void EnsureRequestResponsesDontThrow(IDBRequest* request,
                                       ExceptionState& exception_state) {
    ASSERT_TRUE(request->transaction());
    V8TestingScope scope;

    request->HandleResponse(IDBKey::CreateInvalid());
    request->HandleResponse(CreateNullIDBValueForTesting(scope.GetIsolate()));
    request->HandleResponse(static_cast<int64_t>(0));
    request->HandleResponse();
    request->HandleResponseAdvanceCursor(
        IDBKey::CreateInvalid(), IDBKey::CreateInvalid(),
        CreateNullIDBValueForTesting(scope.GetIsolate()));

    EXPECT_TRUE(!exception_state.HadException());
  }

  void SimulateErrorResult(IDBRequest* request) {
    request->HandleError(nullptr);
  }

  void FinishLoadingResult(IDBRequest* request) {
    V8TestingScope scope;
    Vector<std::unique_ptr<IDBValue>> values;
    values.push_back(CreateIDBValueForTesting(scope.GetIsolate(),
                                              /*create_wrapped_value=*/false));
    request->queue_item_->OnLoadComplete(std::move(values),
                                         /*error=*/nullptr);
  }

  // Creates a new get all `IDBRequest` using `get_all_type` and
  // `get_all_results`. The first element in `get_all_results` represents the
  // synchronously available values; the others are used to simulate values
  // passed through the sink. Verifies the `IDBRequest` completes with
  // `expected_results`.
  void TestGetAll(V8TestingScope& scope,
                  mojom::blink::IDBGetAllResultType get_all_type,
                  Vector<Vector<mojom::blink::IDBRecordPtr>> get_all_results,
                  IDBRecordArray expected_results) {
    // Set up the transaction.
    MockIDBDatabase database_backend;
    MockIDBTransaction transaction_backend;
    base::RunLoop commit_run_loop;
    EXPECT_CALL(transaction_backend, Commit(0))
        .WillOnce(base::test::RunClosure(commit_run_loop.QuitClosure()));
    BuildTransaction(scope, database_backend, transaction_backend);
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    ASSERT_TRUE(transaction_);

    // Create the get all request.
    IDBRequest* request =
        IDBRequest::Create(scope.GetScriptState(), store_.Get(),
                           transaction_.Get(), IDBRequest::AsyncTraceState());
    mojo::AssociatedRemote<mojom::blink::IDBDatabaseGetAllResultSink>
        get_all_sink_remote;

    // Let the transaction transition to inactive. If we start firing results at
    // it while still active, checks will fail.
    scope.PerformMicrotaskCheckpoint();

    // Pass the first batch of results in OnGetAll.
    Vector<mojom::blink::IDBRecordPtr> first_results;
    if (!get_all_results.empty()) {
      first_results = std::move(get_all_results[0]);
    }
    request->OnGetAll(
        get_all_type, std::move(first_results),
        get_all_results.size() <= 1
            ? mojo::NullAssociatedReceiver()
            : get_all_sink_remote.BindNewEndpointAndPassDedicatedReceiver());

    // Stream remaining batches of results to the request.
    for (wtf_size_t i = 1; i < get_all_results.size(); ++i) {
      get_all_sink_remote->ReceiveResults(
          std::move(get_all_results[i]),
          /*done=*/get_all_results.size() == i + 1);
    }

    commit_run_loop.Run();

    // Verify the request completes with the expected results.
    EXPECT_EQ(request->readyState(), V8IDBRequestReadyState::Enum::kDone);
    IDBAny* actual_result = request->ResultAsAny();
    ASSERT_NO_FATAL_FAILURE(ExpectEqualsGetAllResults(
        actual_result, get_all_type, std::move(expected_results)));
  }

  test::TaskEnvironment task_environment_;
  raw_ptr<URLLoaderMockFactory> url_loader_mock_factory_;
  Persistent<IDBDatabase> db_;
  Persistent<IDBTransaction> transaction_;
  Persistent<IDBObjectStore> store_;
  ScopedTestingPlatformSupport<TestingPlatformSupport> platform_;

  // Setup the blob registry to test get all requests that include results with
  // IDB values wrapped in a blob.
  ScopedFakeBlobRegistry fake_blob_registry_{
      /*support_binary_blob_bodies=*/true};

  static constexpr int64_t kTransactionId = 1234;
  static constexpr int64_t kStoreId = 5678;
};

const int64_t IDBRequestTest::kTransactionId;

TEST_F(IDBRequestTest, EventsAfterEarlyDeathStop) {
  V8TestingScope scope;
  MockIDBDatabase database_backend;
  MockIDBTransaction transaction_backend;
  EXPECT_CALL(database_backend, OnDisconnect()).Times(1);
  EXPECT_CALL(transaction_backend, Commit(0)).Times(1);
  BuildTransaction(scope, database_backend, transaction_backend);

  ASSERT_TRUE(!scope.GetExceptionState().HadException());
  ASSERT_TRUE(transaction_);

  IDBRequest* request =
      IDBRequest::Create(scope.GetScriptState(), store_.Get(),
                         transaction_.Get(), IDBRequest::AsyncTraceState());

  EXPECT_EQ(request->readyState(), V8IDBRequestReadyState::Enum::kPending);
  ASSERT_TRUE(!scope.GetExceptionState().HadException());
  ASSERT_TRUE(request->transaction());
  scope.GetExecutionContext()->NotifyContextDestroyed();

  EnsureRequestResponsesDontThrow(request, scope.GetExceptionState());
  transaction_->FlushForTesting();
  database_backend.Flush();

  scope.PerformMicrotaskCheckpoint();
  test::RunPendingTasks();
}

TEST_F(IDBRequestTest, EventsAfterDoneStop) {
  V8TestingScope scope;
  MockIDBDatabase database_backend;
  MockIDBTransaction transaction_backend;
  EXPECT_CALL(database_backend, OnDisconnect()).Times(1);
  EXPECT_CALL(transaction_backend, Commit(0)).Times(1);
  BuildTransaction(scope, database_backend, transaction_backend);

  ASSERT_TRUE(!scope.GetExceptionState().HadException());
  ASSERT_TRUE(transaction_);

  IDBRequest* request =
      IDBRequest::Create(scope.GetScriptState(), store_.Get(),
                         transaction_.Get(), IDBRequest::AsyncTraceState());
  // The transaction won't be ready until it sets itself to inactive.
  scope.PerformMicrotaskCheckpoint();

  ASSERT_TRUE(!scope.GetExceptionState().HadException());
  ASSERT_TRUE(request->transaction());
  request->HandleResponse(CreateIDBValueForTesting(scope.GetIsolate(), false));
  scope.GetExecutionContext()->NotifyContextDestroyed();

  EnsureRequestResponsesDontThrow(request, scope.GetExceptionState());
  transaction_->FlushForTesting();
  database_backend.Flush();
}

TEST_F(IDBRequestTest, EventsAfterEarlyDeathStopWithQueuedResult) {
  V8TestingScope scope;
  MockIDBDatabase database_backend;
  MockIDBTransaction transaction_backend;
  EXPECT_CALL(database_backend, OnDisconnect()).Times(1);
  EXPECT_CALL(transaction_backend, Commit(0)).Times(1);
  BuildTransaction(scope, database_backend, transaction_backend);

  ASSERT_TRUE(!scope.GetExceptionState().HadException());
  ASSERT_TRUE(transaction_);

  IDBRequest* request =
      IDBRequest::Create(scope.GetScriptState(), store_.Get(),
                         transaction_.Get(), IDBRequest::AsyncTraceState());
  EXPECT_EQ(request->readyState(), V8IDBRequestReadyState::Enum::kPending);
  ASSERT_TRUE(!scope.GetExceptionState().HadException());
  ASSERT_TRUE(request->transaction());
  request->HandleResponse(CreateIDBValueForTesting(scope.GetIsolate(), true));
  scope.GetExecutionContext()->NotifyContextDestroyed();

  EnsureRequestResponsesDontThrow(request, scope.GetExceptionState());
  url_loader_mock_factory_->ServeAsynchronousRequests();
  EnsureRequestResponsesDontThrow(request, scope.GetExceptionState());
  transaction_->FlushForTesting();
  database_backend.Flush();

  scope.PerformMicrotaskCheckpoint();
  test::RunPendingTasks();
}

// This test is flaky on Marshmallow 64 bit Tester because the test is
// crashing. See <http://crbug.com/1068057>.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_EventsAfterEarlyDeathStopWithTwoQueuedResults \
  DISABLED_EventsAfterEarlyDeathStopWithTwoQueuedResults
#else
#define MAYBE_EventsAfterEarlyDeathStopWithTwoQueuedResults \
  EventsAfterEarlyDeathStopWithTwoQueuedResults
#endif

TEST_F(IDBRequestTest, MAYBE_EventsAfterEarlyDeathStopWithTwoQueuedResults) {
  V8TestingScope scope;
  MockIDBDatabase database_backend;
  MockIDBTransaction transaction_backend;
  EXPECT_CALL(database_backend, OnDisconnect()).Times(1);
  EXPECT_CALL(transaction_backend, Commit(0)).Times(1);
  BuildTransaction(scope, database_backend, transaction_backend);

  ASSERT_TRUE(!scope.GetExceptionState().HadException());
  ASSERT_TRUE(transaction_);

  IDBRequest* request1 =
      IDBRequest::Create(scope.GetScriptState(), store_.Get(),
                         transaction_.Get(), IDBRequest::AsyncTraceState());
  IDBRequest* request2 =
      IDBRequest::Create(scope.GetScriptState(), store_.Get(),
                         transaction_.Get(), IDBRequest::AsyncTraceState());
  EXPECT_EQ(request1->readyState(), V8IDBRequestReadyState::Enum::kPending);
  EXPECT_EQ(request2->readyState(), V8IDBRequestReadyState::Enum::kPending);
  ASSERT_TRUE(!scope.GetExceptionState().HadException());
  ASSERT_TRUE(request1->transaction());
  ASSERT_TRUE(request2->transaction());
  request1->HandleResponse(CreateIDBValueForTesting(scope.GetIsolate(), true));
  request2->HandleResponse(CreateIDBValueForTesting(scope.GetIsolate(), true));
  scope.GetExecutionContext()->NotifyContextDestroyed();

  EnsureRequestResponsesDontThrow(request1, scope.GetExceptionState());
  EnsureRequestResponsesDontThrow(request2, scope.GetExceptionState());
  url_loader_mock_factory_->ServeAsynchronousRequests();
  EnsureRequestResponsesDontThrow(request1, scope.GetExceptionState());
  EnsureRequestResponsesDontThrow(request2, scope.GetExceptionState());
  transaction_->FlushForTesting();
  database_backend.Flush();

  scope.PerformMicrotaskCheckpoint();
  test::RunPendingTasks();
}

// Regression test for crbug.com/1470485
TEST_F(IDBRequestTest, ErrorWithQueuedLoadingResult) {
  V8TestingScope scope;
  MockIDBDatabase database_backend;
  MockIDBTransaction transaction_backend;
  BuildTransaction(scope, database_backend, transaction_backend);

  IDBRequest* request1 =
      IDBRequest::Create(scope.GetScriptState(), store_.Get(),
                         transaction_.Get(), IDBRequest::AsyncTraceState());
  IDBRequest* request2 =
      IDBRequest::Create(scope.GetScriptState(), store_.Get(),
                         transaction_.Get(), IDBRequest::AsyncTraceState());
  IDBRequest* request3 =
      IDBRequest::Create(scope.GetScriptState(), store_.Get(),
                         transaction_.Get(), IDBRequest::AsyncTraceState());
  // The transaction won't be ready until it sets itself to inactive.
  scope.PerformMicrotaskCheckpoint();

  // Three requests:
  // * the first is just there to block the queue so the error result doesn't
  // dispatch right away.
  // * the second is an error result which will cause the transaction to abort
  // since the result event isn't preventDefault()ed.
  // * the third is another result which is still in the loading state when the
  // transaction starts aborting its requests.
  request1->HandleResponse(CreateIDBValueForTesting(
      scope.GetIsolate(), /*create_wrapped_value=*/true));
  SimulateErrorResult(request2);
  request3->HandleResponse(CreateIDBValueForTesting(
      scope.GetIsolate(), /*create_wrapped_value=*/true));

  FinishLoadingResult(request1);
}

TEST_F(IDBRequestTest, ContextDestroyedWithQueuedErrorResult) {
  V8TestingScope scope;
  MockIDBDatabase database_backend;
  MockIDBTransaction transaction_backend;
  BuildTransaction(scope, database_backend, transaction_backend);

  IDBRequest* request1 =
      IDBRequest::Create(scope.GetScriptState(), store_.Get(),
                         transaction_.Get(), IDBRequest::AsyncTraceState());
  IDBRequest* request2 =
      IDBRequest::Create(scope.GetScriptState(), store_.Get(),
                         transaction_.Get(), IDBRequest::AsyncTraceState());
  // The transaction won't be ready until it sets itself to inactive.
  scope.PerformMicrotaskCheckpoint();

  request1->HandleResponse(CreateIDBValueForTesting(
      scope.GetIsolate(), /*create_wrapped_value=*/true));
  SimulateErrorResult(request2);

  // No crash at the end of this test as the context is destroyed indicates
  // success. This test is potentially flaky when failing because the order of
  // `ContextDestroyed` calls matters to the test, but is not predictable.
}

TEST_F(IDBRequestTest, ConnectionsAfterStopping) {
  V8TestingScope scope;
  const int64_t kVersion = 1;
  const int64_t kOldVersion = 0;
  const IDBDatabaseMetadata metadata;

  {
    MockIDBDatabase mock_database;
    mojo::AssociatedRemote<mojom::blink::IDBDatabase> remote;
    mock_database.Bind(remote.BindNewEndpointAndPassDedicatedReceiver());
    EXPECT_CALL(mock_database, OnDisconnect()).Times(1);

    auto* execution_context = scope.GetExecutionContext();
    IDBTransaction::TransactionMojoRemote transaction_remote(execution_context);
    mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
        transaction_receiver =
            transaction_remote.BindNewEndpointAndPassReceiver(
                blink::scheduler::GetSingleThreadTaskRunnerForTesting());
    transaction_receiver.EnableUnassociatedUsage();

    auto* factory = MakeGarbageCollected<IDBFactory>(execution_context);
    auto* request = MakeGarbageCollected<IDBOpenDBRequest>(
        scope.GetScriptState(), factory, String(),
        mojo::NullAssociatedReceiver(), std::move(transaction_remote),
        kTransactionId, kVersion, IDBRequest::AsyncTraceState());
    EXPECT_EQ(request->readyState(), V8IDBRequestReadyState::Enum::kPending);
    std::unique_ptr<IDBFactoryClient> factory_client =
        request->CreateFactoryClient();

    scope.GetExecutionContext()->NotifyContextDestroyed();
    factory_client->UpgradeNeeded(remote.Unbind(), kOldVersion,
                                  mojom::IDBDataLoss::None, String(), metadata);
    platform_->RunUntilIdle();
  }

  {
    MockIDBDatabase mock_database;
    mojo::AssociatedRemote<mojom::blink::IDBDatabase> remote;
    mock_database.Bind(remote.BindNewEndpointAndPassDedicatedReceiver());
    EXPECT_CALL(mock_database, OnDisconnect()).Times(1);

    auto* execution_context = scope.GetExecutionContext();
    IDBTransaction::TransactionMojoRemote transaction_remote(execution_context);
    mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
        transaction_receiver =
            transaction_remote.BindNewEndpointAndPassReceiver(
                blink::scheduler::GetSingleThreadTaskRunnerForTesting());
    transaction_receiver.EnableUnassociatedUsage();

    auto* factory = MakeGarbageCollected<IDBFactory>(execution_context);
    auto* request = MakeGarbageCollected<IDBOpenDBRequest>(
        scope.GetScriptState(), factory, String(),
        mojo::NullAssociatedReceiver(), std::move(transaction_remote),
        kTransactionId, kVersion, IDBRequest::AsyncTraceState());
    EXPECT_EQ(request->readyState(), V8IDBRequestReadyState::Enum::kPending);
    std::unique_ptr<IDBFactoryClient> factory_client =
        request->CreateFactoryClient();

    scope.GetExecutionContext()->NotifyContextDestroyed();
    factory_client->OpenSuccess(remote.Unbind(), metadata);
    platform_->RunUntilIdle();
  }
}

TEST_F(IDBRequestTest, GetAllKeysEmpty) {
  V8TestingScope scope;
  ASSERT_NO_FATAL_FAILURE(TestGetAll(scope,
                                     mojom::blink::IDBGetAllResultType::Keys,
                                     /*get_all_results=*/{},
                                     /*expected_results=*/{}));
}

TEST_F(IDBRequestTest, GetAllValuesEmpty) {
  V8TestingScope scope;
  ASSERT_NO_FATAL_FAILURE(TestGetAll(scope,
                                     mojom::blink::IDBGetAllResultType::Values,
                                     /*get_all_results=*/{},
                                     /*expected_results=*/{}));
}

TEST_F(IDBRequestTest, GetAllRecordsEmpty) {
  V8TestingScope scope;
  ASSERT_NO_FATAL_FAILURE(TestGetAll(scope,
                                     mojom::blink::IDBGetAllResultType::Records,
                                     /*get_all_results=*/{},
                                     /*expected_results=*/{}));
}

TEST_F(IDBRequestTest, GetAllKeys) {
  Vector<Vector<mojom::blink::IDBRecordPtr>> get_all_results;
  get_all_results.push_back(GenerateGetAllResults(
      /*result_count=*/3, /*generate_primary_key=*/true,
      /*generate_value=*/false, /*generate_index_key=*/false));
  get_all_results.push_back(GenerateGetAllResults(
      /*result_count=*/2, /*generate_primary_key=*/true,
      /*generate_value=*/false, /*generate_index_key=*/false));

  V8TestingScope scope;
  IDBRecordArray expected_results = ToIDBRecordArray(get_all_results);
  ASSERT_NO_FATAL_FAILURE(
      TestGetAll(scope, mojom::blink::IDBGetAllResultType::Keys,
                 std::move(get_all_results), std::move(expected_results)));
}

TEST_F(IDBRequestTest, GetAllValues) {
  Vector<Vector<mojom::blink::IDBRecordPtr>> get_all_results;
  get_all_results.push_back(GenerateGetAllResults(
      /*result_count=*/5, /*generate_primary_key=*/false,
      /*generate_value=*/true, /*generate_index_key=*/false));
  get_all_results.push_back(GenerateGetAllResults(
      /*result_count=*/7, /*generate_primary_key=*/false,
      /*generate_value=*/true, /*generate_index_key=*/false));

  V8TestingScope scope;
  IDBRecordArray expected_results = ToIDBRecordArray(get_all_results);
  ASSERT_NO_FATAL_FAILURE(
      TestGetAll(scope, mojom::blink::IDBGetAllResultType::Values,
                 std::move(get_all_results), std::move(expected_results)));
}

TEST_F(IDBRequestTest, GetAllValuesWithBlob) {
  V8TestingScope scope;

  Vector<Vector<mojom::blink::IDBRecordPtr>> get_all_results;
  get_all_results.push_back(GenerateGetAllResults(
      /*result_count=*/11, /*generate_primary_key=*/false,
      /*generate_value=*/true, /*generate_index_key=*/false));

  IDBRecordArray expected_results = ToIDBRecordArray(get_all_results);

  // Append a blob value to the results.
  const uint8_t array_buffer_bytes[] = {1, 2, 3, 4, 5, 6, 7, 8};
  v8::Local<v8::ArrayBuffer> array_buffer =
      CreateArrayBuffer(scope.GetIsolate(), array_buffer_bytes);

  mojom::blink::IDBReturnValuePtr blob_return_value =
      CreateIDBReturnValuePtrWithBlob(scope.GetIsolate(), array_buffer);

  get_all_results.back().emplace_back(mojom::blink::IDBRecord::New(
      /*primary_key=*/std::nullopt, std::move(blob_return_value),
      /*index_key=*/std::nullopt));

  // Append the unwrapped blob value to the expected results.
  std::unique_ptr<IDBValue> blob_expected_value =
      CreateIDBValueWithV8Value(scope.GetIsolate(), array_buffer);

  expected_results.values.emplace_back(std::move(blob_expected_value));

  ASSERT_NO_FATAL_FAILURE(
      TestGetAll(scope, mojom::blink::IDBGetAllResultType::Values,
                 std::move(get_all_results), std::move(expected_results)));
}

TEST_F(IDBRequestTest, GetAllValuesWithInjectedKey) {
  Vector<Vector<mojom::blink::IDBRecordPtr>> get_all_results;
  get_all_results.push_back(GenerateGetAllResults(
      /*result_count=*/6, /*generate_primary_key=*/false,
      /*generate_value=*/true, /*generate_index_key=*/false));

  std::unique_ptr<IDBKey> injected_primary_key =
      IDBKey::CreateString(u"injected_primary_key");
  IDBKeyPath injected_key_path("injected_key_path");

  // Add an injected key to the last result.
  mojom::blink::IDBReturnValuePtr& last_value =
      get_all_results.back().back()->return_value;
  last_value->primary_key = IDBKey::Clone(injected_primary_key);
  last_value->key_path = injected_key_path;

  IDBRecordArray expected_results = ToIDBRecordArray(get_all_results);

  V8TestingScope scope;
  ASSERT_NO_FATAL_FAILURE(
      TestGetAll(scope, mojom::blink::IDBGetAllResultType::Values,
                 std::move(get_all_results), std::move(expected_results)));
}

TEST_F(IDBRequestTest, GetAllRecords) {
  Vector<Vector<mojom::blink::IDBRecordPtr>> get_all_results;
  get_all_results.push_back(GenerateGetAllResults(
      /*result_count=*/10, /*generate_primary_key=*/true,
      /*generate_value=*/true, /*generate_index_key=*/true));
  get_all_results.push_back(GenerateGetAllResults(
      /*result_count=*/9, /*generate_primary_key=*/true,
      /*generate_value=*/true, /*generate_index_key=*/true));

  V8TestingScope scope;
  IDBRecordArray expected_results = ToIDBRecordArray(get_all_results);
  ASSERT_NO_FATAL_FAILURE(
      TestGetAll(scope, mojom::blink::IDBGetAllResultType::Records,
                 std::move(get_all_results), std::move(expected_results)));
}

TEST_F(IDBRequestTest, GetAllRecordsWithoutIndexKeys) {
  Vector<Vector<mojom::blink::IDBRecordPtr>> get_all_results;
  get_all_results.push_back(GenerateGetAllResults(
      /*result_count=*/10, /*generate_primary_key=*/true,
      /*generate_value=*/true, /*generate_index_key=*/false));
  get_all_results.push_back(GenerateGetAllResults(
      /*result_count=*/9, /*generate_primary_key=*/true,
      /*generate_value=*/true, /*generate_index_key=*/false));

  V8TestingScope scope;
  IDBRecordArray expected_results = ToIDBRecordArray(get_all_results);
  ASSERT_NO_FATAL_FAILURE(
      TestGetAll(scope, mojom::blink::IDBGetAllResultType::Records,
                 std::move(get_all_results), std::move(expected_results)));
}

TEST_F(IDBRequestTest, GetAllRecordsWithBlob) {
  V8TestingScope scope;

  Vector<Vector<mojom::blink::IDBRecordPtr>> get_all_results;
  get_all_results.push_back(GenerateGetAllResults(
      /*result_count=*/5, /*generate_primary_key=*/true,
      /*generate_value=*/true, /*generate_index_key=*/true));

  IDBRecordArray expected_results = ToIDBRecordArray(get_all_results);

  // Append a blob value to the results.
  const uint8_t array_buffer_bytes[] = {100, 101, 102, 103, 104, 105,
                                        106, 107, 108, 109, 110, 111,
                                        112, 113, 114, 115, 116};
  v8::Local<v8::ArrayBuffer> array_buffer =
      CreateArrayBuffer(scope.GetIsolate(), array_buffer_bytes);

  mojom::blink::IDBReturnValuePtr blob_return_value =
      CreateIDBReturnValuePtrWithBlob(scope.GetIsolate(), array_buffer);

  std::unique_ptr<IDBKey> blob_primary_key =
      IDBKey::CreateString(u"blob_primary_key");
  std::unique_ptr<IDBKey> blob_index_key =
      IDBKey::CreateString(u"blob_index_key");

  get_all_results.back().emplace_back(mojom::blink::IDBRecord::New(
      IDBKey::Clone(blob_primary_key), std::move(blob_return_value),
      IDBKey::Clone(blob_index_key)));

  // Append the unwrapped blob value to the expected results.
  std::unique_ptr<IDBValue> blob_expected_value =
      CreateIDBValueWithV8Value(scope.GetIsolate(), array_buffer);

  expected_results.primary_keys.emplace_back(std::move(blob_primary_key));
  expected_results.values.emplace_back(std::move(blob_expected_value));
  expected_results.index_keys.emplace_back(std::move(blob_index_key));

  ASSERT_NO_FATAL_FAILURE(
      TestGetAll(scope, mojom::blink::IDBGetAllResultType::Records,
                 std::move(get_all_results), std::move(expected_results)));
}

TEST_F(IDBRequestTest, GetAllRecordsWithInjectedKey) {
  Vector<Vector<mojom::blink::IDBRecordPtr>> get_all_results;
  get_all_results.push_back(GenerateGetAllResults(
      /*result_count=*/6, /*generate_primary_key=*/true,
      /*generate_value=*/true, /*generate_index_key=*/true));

  std::unique_ptr<IDBKey> injected_primary_key =
      IDBKey::CreateString(u"injected_primary_key");
  IDBKeyPath injected_key_path("injected_key_path");

  // Add an injected key to the last result.
  mojom::blink::IDBReturnValuePtr& last_value =
      get_all_results.back().back()->return_value;
  last_value->primary_key = IDBKey::Clone(injected_primary_key);
  last_value->key_path = injected_key_path;

  IDBRecordArray expected_results = ToIDBRecordArray(get_all_results);

  V8TestingScope scope;
  ASSERT_NO_FATAL_FAILURE(
      TestGetAll(scope, mojom::blink::IDBGetAllResultType::Records,
                 std::move(get_all_results), std::move(expected_results)));
}

// Results streamed through the get all sink must not be delivered while the
// execution context is paused, matching every other IndexedDB endpoint.
TEST_F(IDBRequestTest, GetAllSinkResultsDeferredWhilePaused) {
  V8TestingScope scope;
  MockIDBDatabase database_backend;
  MockIDBTransaction transaction_backend;
  base::RunLoop commit_run_loop;
  EXPECT_CALL(transaction_backend, Commit(0))
      .WillOnce(base::test::RunClosure(commit_run_loop.QuitClosure()));
  BuildTransaction(scope, database_backend, transaction_backend);
  ASSERT_TRUE(!scope.GetExceptionState().HadException());
  ASSERT_TRUE(transaction_);

  IDBRequest* request =
      IDBRequest::Create(scope.GetScriptState(), store_.Get(),
                         transaction_.Get(), IDBRequest::AsyncTraceState());
  bool success_fired = false;
  request->addEventListener(event_type_names::kSuccess,
                            MakeGarbageCollected<CallbackEventListener>(
                                BindOnce([](bool* fired) { *fired = true; },
                                         base::Unretained(&success_fired))));
  scope.PerformMicrotaskCheckpoint();

  Vector<Vector<mojom::blink::IDBRecordPtr>> get_all_results;
  get_all_results.push_back(GenerateGetAllResults(
      /*result_count=*/2, /*generate_primary_key=*/false,
      /*generate_value=*/true, /*generate_index_key=*/false));
  get_all_results.push_back(GenerateGetAllResults(
      /*result_count=*/2, /*generate_primary_key=*/false,
      /*generate_value=*/true, /*generate_index_key=*/false));
  IDBRecordArray expected_results = ToIDBRecordArray(get_all_results);

  mojo::AssociatedRemote<mojom::blink::IDBDatabaseGetAllResultSink>
      get_all_sink_remote;
  request->OnGetAll(
      mojom::blink::IDBGetAllResultType::Values, std::move(get_all_results[0]),
      get_all_sink_remote.BindNewEndpointAndPassDedicatedReceiver());

  scope.GetPage().SetPaused(true);
  get_all_sink_remote->ReceiveResults(std::move(get_all_results[1]),
                                      /*done=*/true);
  platform_->RunUntilIdle();
  EXPECT_EQ(request->readyState(), V8IDBRequestReadyState::Enum::kPending);
  EXPECT_FALSE(success_fired);

  scope.GetPage().SetPaused(false);
  commit_run_loop.Run();
  EXPECT_EQ(request->readyState(), V8IDBRequestReadyState::Enum::kDone);
  EXPECT_TRUE(success_fired);
  ASSERT_NO_FATAL_FAILURE(ExpectEqualsGetAllResults(
      request->ResultAsAny(), mojom::blink::IDBGetAllResultType::Values,
      std::move(expected_results)));
}

TEST_F(IDBRequestTest, AbortGetAll) {
  V8TestingScope scope;

  // Set up the transaction.
  MockIDBDatabase database_backend;
  MockIDBTransaction transaction_backend;
  BuildTransaction(scope, database_backend, transaction_backend);
  ASSERT_TRUE(!scope.GetExceptionState().HadException());
  ASSERT_TRUE(transaction_);

  // Create the get all request.
  IDBRequest* request =
      IDBRequest::Create(scope.GetScriptState(), store_.Get(),
                         transaction_.Get(), IDBRequest::AsyncTraceState());
  mojo::AssociatedRemote<mojom::blink::IDBDatabaseGetAllResultSink>
      get_all_sink_remote;
  request->OnGetAll(
      mojom::blink::IDBGetAllResultType::Values,
      Vector<mojom::blink::IDBRecordPtr>(),
      get_all_sink_remote.BindNewEndpointAndPassDedicatedReceiver());

  // Abort the request and verify the results.
  request->Abort(/*queue_dispatch=*/true);
  scope.PerformMicrotaskCheckpoint();
  platform_->RunUntilIdle();

  EXPECT_EQ(request->readyState(), V8IDBRequestReadyState::Enum::kDone);

  IDBAny* actual_result = request->ResultAsAny();
  ASSERT_NE(actual_result, nullptr);
  EXPECT_EQ(actual_result->GetType(), IDBAny::Type::kUndefinedType);

  NonThrowableExceptionState exception_state;
  DOMException* error = request->error(exception_state);
  ASSERT_NE(error, nullptr);
  EXPECT_EQ(error->name(), "AbortError");
}

TEST_F(IDBRequestTest, AbortGetAllWhileReceivingValues) {
  V8TestingScope scope;

  // Set up the transaction.
  MockIDBDatabase database_backend;
  MockIDBTransaction transaction_backend;
  BuildTransaction(scope, database_backend, transaction_backend);
  ASSERT_TRUE(!scope.GetExceptionState().HadException());
  ASSERT_TRUE(transaction_);

  // Create the get all request.
  IDBRequest* request =
      IDBRequest::Create(scope.GetScriptState(), store_.Get(),
                         transaction_.Get(), IDBRequest::AsyncTraceState());
  mojo::AssociatedRemote<mojom::blink::IDBDatabaseGetAllResultSink>
      get_all_sink_remote;
  request->OnGetAll(
      mojom::blink::IDBGetAllResultType::Values,
      Vector<mojom::blink::IDBRecordPtr>(),
      get_all_sink_remote.BindNewEndpointAndPassDedicatedReceiver());

  // Stream a batch of results to the request.
  Vector<mojom::blink::IDBRecordPtr> records = GenerateGetAllResults(
      /*result_count=*/3, /*generate_primary_key=*/false,
      /*generate_value=*/true, /*generate_index_key=*/false);
  get_all_sink_remote->ReceiveResults(std::move(records),
                                      /*done=*/false);

  // Wait for the request to process the result records before aborting.
  platform_->RunUntilIdle();

  // Abort the request and verify the results.
  request->Abort(/*queue_dispatch=*/true);
  scope.PerformMicrotaskCheckpoint();
  platform_->RunUntilIdle();

  EXPECT_EQ(request->readyState(), V8IDBRequestReadyState::Enum::kDone);

  IDBAny* actual_result = request->ResultAsAny();
  ASSERT_NE(actual_result, nullptr);
  EXPECT_EQ(actual_result->GetType(), IDBAny::Type::kUndefinedType);

  NonThrowableExceptionState exception_state;
  DOMException* error = request->error(exception_state);
  ASSERT_NE(error, nullptr);
  EXPECT_EQ(error->name(), "AbortError");
}

TEST_F(IDBRequestTest, AbortGetAllWhileLoadingValues) {
  V8TestingScope scope;

  // Remove the blob registry to force timeouts when loading blob values. This
  // gives the test a chance to abort the request while waiting for the blob to
  // load.
  BlobDataHandle::SetBlobRegistryForTesting(nullptr);

  // Set up the transaction.
  MockIDBDatabase database_backend;
  MockIDBTransaction transaction_backend;
  BuildTransaction(scope, database_backend, transaction_backend);
  ASSERT_TRUE(!scope.GetExceptionState().HadException());
  ASSERT_TRUE(transaction_);

  // Create the get all request.
  IDBRequest* request =
      IDBRequest::Create(scope.GetScriptState(), store_.Get(),
                         transaction_.Get(), IDBRequest::AsyncTraceState());
  mojo::AssociatedRemote<mojom::blink::IDBDatabaseGetAllResultSink>
      get_all_sink_remote;
  request->OnGetAll(
      mojom::blink::IDBGetAllResultType::Values,
      Vector<mojom::blink::IDBRecordPtr>(),
      get_all_sink_remote.BindNewEndpointAndPassDedicatedReceiver());

  // Stream a batch of results to the request.  Include a blob value that
  // requires loading.
  const uint8_t array_buffer_bytes[] = {200, 201};
  v8::Local<v8::ArrayBuffer> array_buffer =
      CreateArrayBuffer(scope.GetIsolate(), array_buffer_bytes);

  mojom::blink::IDBReturnValuePtr blob_return_value =
      CreateIDBReturnValuePtrWithBlob(scope.GetIsolate(), array_buffer);

  Vector<mojom::blink::IDBRecordPtr> records = GenerateGetAllResults(
      /*result_count=*/3, /*generate_primary_key=*/false,
      /*generate_value=*/true, /*generate_index_key=*/false);
  records.emplace_back(mojom::blink::IDBRecord::New(
      /*primary_key=*/std::nullopt, std::move(blob_return_value),
      /*index_key=*/std::nullopt));

  get_all_sink_remote->ReceiveResults(std::move(records),
                                      /*done=*/true);

  // Wait for the request to load the result values before aborting.
  platform_->RunUntilIdle();

  // Abort the request and verify the results.
  request->Abort(/*queue_dispatch=*/true);
  scope.PerformMicrotaskCheckpoint();
  platform_->RunUntilIdle();

  EXPECT_EQ(request->readyState(), V8IDBRequestReadyState::Enum::kDone);

  IDBAny* actual_result = request->ResultAsAny();
  ASSERT_NE(actual_result, nullptr);
  EXPECT_EQ(actual_result->GetType(), IDBAny::Type::kUndefinedType);

  NonThrowableExceptionState exception_state;
  DOMException* error = request->error(exception_state);
  ASSERT_NE(error, nullptr);
  EXPECT_EQ(error->name(), "AbortError");
}

// Expose private state for testing.
class AsyncTraceStateForTesting : public IDBRequest::AsyncTraceState {
 public:
  explicit AsyncTraceStateForTesting(IDBRequest::TypeForMetrics type)
      : IDBRequest::AsyncTraceState(type) {}
  AsyncTraceStateForTesting() = default;
  AsyncTraceStateForTesting(AsyncTraceStateForTesting&& other)
      : IDBRequest::AsyncTraceState(std::move(other)) {}
  AsyncTraceStateForTesting& operator=(AsyncTraceStateForTesting&& rhs) {
    AsyncTraceState::operator=(std::move(rhs));
    return *this;
  }

  std::optional<IDBRequest::TypeForMetrics> type() const {
    return IDBRequest::AsyncTraceState::type();
  }
  const base::TimeTicks& start_time() const {
    return IDBRequest::AsyncTraceState::start_time();
  }
  size_t id() const {
    return static_cast<size_t>(IDBRequest::AsyncTraceState::id());
  }
};

TEST(IDBRequestAsyncTraceStateTest, EmptyConstructor) {
  AsyncTraceStateForTesting state;

  EXPECT_FALSE(state.type());
  EXPECT_TRUE(state.IsEmpty());
}

TEST(IDBRequestAsyncTraceStateTest, MoveConstructor) {
  IDBRequest::TypeForMetrics type =
      IDBRequest::TypeForMetrics::kObjectStoreGetAllKeys;
  AsyncTraceStateForTesting source_state(type);
  size_t id = source_state.id();
  base::TimeTicks start_time = source_state.start_time();

  AsyncTraceStateForTesting state(std::move(source_state));
  EXPECT_EQ(type, *state.type());
  EXPECT_EQ(id, state.id());
  EXPECT_EQ(start_time, state.start_time());
  EXPECT_TRUE(source_state.IsEmpty());
}

TEST(IDBRequestAsyncTraceStateTest, MoveAssignment) {
  IDBRequest::TypeForMetrics type =
      IDBRequest::TypeForMetrics::kObjectStoreGetAllKeys;
  AsyncTraceStateForTesting source_state(type);
  size_t id = source_state.id();
  base::TimeTicks start_time = source_state.start_time();

  AsyncTraceStateForTesting state;
  EXPECT_TRUE(state.IsEmpty());

  state = std::move(source_state);
  EXPECT_EQ(type, *state.type());
  EXPECT_EQ(id, state.id());
  EXPECT_EQ(start_time, state.start_time());
  EXPECT_TRUE(source_state.IsEmpty());
}

class IDBRequestTestWithDeduplication : public IDBRequestTest {
 public:
  void SetUp() override {
    IDBRequestTest::SetUp();
    feature_list_.InitAndEnableFeature(
        features::kIndexedDBConnectionDeduplication);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

namespace {

class MockIDBFactory : public mojom::blink::IDBFactory {
 public:
  MockIDBFactory() = default;
  ~MockIDBFactory() override = default;

  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.Bind(
        mojo::PendingReceiver<mojom::blink::IDBFactory>(std::move(handle)));
  }

  // mojom::blink::IDBFactory implementation:
  MOCK_METHOD(void, GetDatabaseInfo, (GetDatabaseInfoCallback), (override));
  MOCK_METHOD(
      void,
      Open,
      (mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient> client,
       mojo::PendingAssociatedRemote<mojom::blink::IDBDatabaseCallbacks>
           database_callbacks,
       const String& name,
       int64_t version,
       mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
           transaction_receiver,
       int64_t transaction_id,
       int32_t priority,
       std::optional<int64_t> shared_connection_id),
      (override));
  MOCK_METHOD(
      void,
      DeleteDatabase,
      (mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient> client,
       const String& name,
       bool force_close),
      (override));

 private:
  mojo::Receiver<mojom::blink::IDBFactory> receiver_{this};
};

}  // namespace

TEST_F(IDBRequestTestWithDeduplication, Basic) {
  V8TestingScope scope(KURL("https://example.com"));
  MockIDBFactory mock_idb_factory;

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_,
      base::BindRepeating(&MockIDBFactory::Bind,
                          base::Unretained(&mock_idb_factory)));

  auto* factory = MakeGarbageCollected<IDBFactory>(scope.GetExecutionContext());

  // Start first open request (no version).
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory,
                Open(_, _, String("db1"), IDBDatabaseMetadata::kNoVersion, _, _,
                     _, testing::Eq(std::nullopt)))
        .WillOnce([&]() { run_loop.Quit(); });

    factory->open(scope.GetScriptState(), "db1", scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
  }

  // Start second open request with an explicit version, replacing the primary.
  int64_t primary_transaction_id = 0;
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 1, _, _, _,
                                       testing::Eq(std::nullopt)))
        .WillOnce([&](auto, auto, const String&, int64_t, auto,
                      int64_t transaction_id, int32_t, std::optional<int64_t>) {
          primary_transaction_id = transaction_id;
          run_loop.Quit();
        });

    factory->open(scope.GetScriptState(), "db1", 1, scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
  }

  // Start third open request (piggybacks on the latest primary request).
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory,
                Open(_, _, String("db1"), 1, _, _, _,
                     testing::Optional(primary_transaction_id)))
        .WillOnce([&]() { run_loop.Quit(); });

    factory->open(scope.GetScriptState(), "db1", 1, scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
  }

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_, {});
}

TEST_F(IDBRequestTestWithDeduplication, UpgradeInvalidatesCache) {
  V8TestingScope scope(KURL("https://example.com"));
  MockIDBFactory mock_idb_factory;

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_,
      base::BindRepeating(&MockIDBFactory::Bind,
                          base::Unretained(&mock_idb_factory)));

  MockIDBDatabase mock_database;
  EXPECT_CALL(mock_database, OnDisconnect()).Times(testing::AnyNumber());

  // We expect three Open calls:
  // 1. First open (v1): primary, no shared_connection_id.
  //    We will make this succeed to populate the cache.
  // 2. Second open (v2, upgrade): no shared_connection_id.
  //    This should trigger cache invalidation.
  // 3. Third open (v1): since cache was invalidated, this should NOT piggyback.
  //    So no shared_connection_id.

  auto* factory = MakeGarbageCollected<IDBFactory>(scope.GetExecutionContext());

  // 1. First open (v1)
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 1, _, _, _,
                                       testing::Eq(std::nullopt)))
        .WillOnce(
            [&](mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
                    client,
                mojo::PendingAssociatedRemote<
                    mojom::blink::IDBDatabaseCallbacks> database_callbacks,
                const String& name, int64_t version,
                mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
                    transaction_receiver,
                int64_t transaction_id, int32_t priority,
                std::optional<int64_t> shared_connection_id) {
              mojo::AssociatedRemote<mojom::blink::IDBFactoryClient>
                  client_remote(std::move(client));
              mojo::PendingAssociatedRemote<mojom::blink::IDBDatabase>
                  pending_db;
              mock_database.Bind(
                  pending_db.InitWithNewEndpointAndPassReceiver());
              IDBDatabaseMetadata metadata;
              metadata.name = name;
              metadata.version = version;
              client_remote->OpenSuccess(std::move(pending_db), metadata);
              client_remote.FlushForTesting();
              run_loop.Quit();
            });

    Persistent<IDBOpenDBRequest> request = factory->open(
        scope.GetScriptState(), "db1", 1, scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
    EXPECT_EQ(request->readyState(), V8IDBRequestReadyState::Enum::kDone);
  }

  // 2. Start second open request (v2, upgrade).
  // This should detect version mismatch with cached v1 connection,
  // and trigger RemoveSharedConnection("db1").
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 2, _, _, _,
                                       testing::Eq(std::nullopt)))
        .WillOnce([&]() { run_loop.Quit(); });

    Persistent<IDBOpenDBRequest> request = factory->open(
        scope.GetScriptState(), "db1", 2, scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
  }

  // 3. Start third open request (v1) again.
  // It should NOT piggyback because the cache was invalidated.
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 1, _, _, _,
                                       testing::Eq(std::nullopt)))
        .WillOnce([&]() { run_loop.Quit(); });

    Persistent<IDBOpenDBRequest> request = factory->open(
        scope.GetScriptState(), "db1", 1, scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
  }

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_, {});
}

TEST_F(IDBRequestTestWithDeduplication, ShareCachedConnection) {
  V8TestingScope scope(KURL("https://example.com"));
  MockIDBFactory mock_idb_factory;

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_,
      base::BindRepeating(&MockIDBFactory::Bind,
                          base::Unretained(&mock_idb_factory)));

  MockIDBDatabase mock_database;
  EXPECT_CALL(mock_database, OnDisconnect()).Times(testing::AnyNumber());

  // We expect:
  // 1. First open (v1): primary, no shared_connection_id.
  //    We will make this succeed to populate the cache.
  // 2. Second open (v1): since v1 is cached, it should share it ->
  // shared_connection_id set.

  auto* factory = MakeGarbageCollected<IDBFactory>(scope.GetExecutionContext());

  // 1. First open (v1)
  int64_t first_transaction_id = 0;
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 1, _, _, _,
                                       testing::Eq(std::nullopt)))
        .WillOnce(
            [&](mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
                    client,
                mojo::PendingAssociatedRemote<
                    mojom::blink::IDBDatabaseCallbacks> database_callbacks,
                const String& name, int64_t version,
                mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
                    transaction_receiver,
                int64_t transaction_id, int32_t priority,
                std::optional<int64_t> shared_connection_id) {
              first_transaction_id = transaction_id;
              mojo::AssociatedRemote<mojom::blink::IDBFactoryClient>
                  client_remote(std::move(client));
              mojo::PendingAssociatedRemote<mojom::blink::IDBDatabase>
                  pending_db;
              mock_database.Bind(
                  pending_db.InitWithNewEndpointAndPassReceiver());
              IDBDatabaseMetadata metadata;
              metadata.name = name;
              metadata.version = version;
              client_remote->OpenSuccess(std::move(pending_db), metadata);
              client_remote.FlushForTesting();
              run_loop.Quit();
            });

    Persistent<IDBOpenDBRequest> request = factory->open(
        scope.GetScriptState(), "db1", 1, scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
    EXPECT_EQ(request->readyState(), V8IDBRequestReadyState::Enum::kDone);
  }

  // 2. Second open (v1) -> should share -> Open(v1, first_transaction_id)
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 1, _, _, _,
                                       testing::Optional(first_transaction_id)))
        .WillOnce([&]() { run_loop.Quit(); });

    Persistent<IDBOpenDBRequest> request = factory->open(
        scope.GetScriptState(), "db1", 1, scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
  }

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_, {});
}

TEST_F(IDBRequestTestWithDeduplication, LowerVersionDoesNotInvalidateCache) {
  V8TestingScope scope(KURL("https://example.com"));
  MockIDBFactory mock_idb_factory;

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_,
      base::BindRepeating(&MockIDBFactory::Bind,
                          base::Unretained(&mock_idb_factory)));

  MockIDBDatabase mock_database;
  EXPECT_CALL(mock_database, OnDisconnect()).Times(testing::AnyNumber());

  // We expect:
  // 1. First open (v2): primary, no shared_connection_id.
  //    We will make this succeed to populate the cache with v2.
  // 2. Second open (v1): version < cached_version (2).
  //    This should NOT invalidate cache, but should NOT share connection (since
  //    version mismatch). So it should call Open(v1, not shared).
  // 3. Third open (v2): should still find v2 in cache and share it -> Open(v2,
  // shared).

  auto* factory = MakeGarbageCollected<IDBFactory>(scope.GetExecutionContext());

  // 1. First open (v2)
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 2, _, _, _,
                                       testing::Eq(std::nullopt)))
        .WillOnce(
            [&](mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
                    client,
                mojo::PendingAssociatedRemote<
                    mojom::blink::IDBDatabaseCallbacks> database_callbacks,
                const String& name, int64_t version,
                mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
                    transaction_receiver,
                int64_t transaction_id, int32_t priority,
                std::optional<int64_t> shared_connection_id) {
              mojo::AssociatedRemote<mojom::blink::IDBFactoryClient>
                  client_remote(std::move(client));
              mojo::PendingAssociatedRemote<mojom::blink::IDBDatabase>
                  pending_db;
              mock_database.Bind(
                  pending_db.InitWithNewEndpointAndPassReceiver());
              IDBDatabaseMetadata metadata;
              metadata.name = name;
              metadata.version = version;
              client_remote->OpenSuccess(std::move(pending_db), metadata);
              client_remote.FlushForTesting();
              run_loop.Quit();
            });

    Persistent<IDBOpenDBRequest> request = factory->open(
        scope.GetScriptState(), "db1", 2, scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
    EXPECT_EQ(request->readyState(), V8IDBRequestReadyState::Enum::kDone);
  }

  // 2. Second open (v1) -> lower version -> Open(v1, not shared)
  // Note: In a real run, this request would fail on the browser side with a
  // VersionError because the database is already at v2. We only verify here
  // that the renderer doesn't try to share the v2 connection, and (in Step 3)
  // that this "failure" doesn't invalidate the cached v2 connection.
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 1, _, _, _,
                                       testing::Eq(std::nullopt)))
        .WillOnce([&]() { run_loop.Quit(); });

    Persistent<IDBOpenDBRequest> request = factory->open(
        scope.GetScriptState(), "db1", 1, scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
  }

  // 3. Third open (v2) -> still shares v2 -> Open(v2, shared)
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 2, _, _, _,
                                       testing::Ne(std::nullopt)))
        .WillOnce([&]() { run_loop.Quit(); });

    Persistent<IDBOpenDBRequest> request = factory->open(
        scope.GetScriptState(), "db1", 2, scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
  }

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_, {});
}

TEST_F(IDBRequestTestWithDeduplication,
       DeleteDatabaseInvalidatesCacheAndPendingMap) {
  V8TestingScope scope(KURL("https://example.com"));
  MockIDBFactory mock_idb_factory;

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_,
      base::BindRepeating(&MockIDBFactory::Bind,
                          base::Unretained(&mock_idb_factory)));

  MockIDBDatabase mock_database;
  EXPECT_CALL(mock_database, OnDisconnect()).Times(testing::AnyNumber());

  // We expect:
  // 1. First open (v1): primary, no shared_connection_id.
  //    We will make this succeed to populate the cache.
  // 2. Second open (v1): should piggyback -> shared_connection_id set.
  //    We will NOT respond to it, so it remains pending.
  // 3. DeleteDatabase: should invalidate cache and pending map.
  // 4. Third open (v1): since cache and pending map were invalidated, this
  // should NOT piggyback.
  //    So no shared_connection_id.

  auto* factory = MakeGarbageCollected<IDBFactory>(scope.GetExecutionContext());

  mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
      keep_alive_client;

  // 1. First open (v1) -> succeeds
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 1, _, _, _,
                                       testing::Eq(std::nullopt)))
        .WillOnce(
            [&](mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
                    client,
                mojo::PendingAssociatedRemote<
                    mojom::blink::IDBDatabaseCallbacks> database_callbacks,
                const String& name, int64_t version,
                mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
                    transaction_receiver,
                int64_t transaction_id, int32_t priority,
                std::optional<int64_t> shared_connection_id) {
              mojo::AssociatedRemote<mojom::blink::IDBFactoryClient>
                  client_remote(std::move(client));
              mojo::PendingAssociatedRemote<mojom::blink::IDBDatabase>
                  pending_db;
              mock_database.Bind(
                  pending_db.InitWithNewEndpointAndPassReceiver());
              IDBDatabaseMetadata metadata;
              metadata.name = name;
              metadata.version = version;
              client_remote->OpenSuccess(std::move(pending_db), metadata);
              client_remote.FlushForTesting();
              run_loop.Quit();
            });

    Persistent<IDBOpenDBRequest> request = factory->open(
        scope.GetScriptState(), "db1", 1, scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
    EXPECT_EQ(request->readyState(), V8IDBRequestReadyState::Enum::kDone);
  }

  // 2. Second open (v1) -> should share -> Open(v1, shared)
  //    We will NOT respond to it, so it remains pending.
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 1, _, _, _,
                                       testing::Ne(std::nullopt)))
        .WillOnce(
            [&](mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
                    client,
                mojo::PendingAssociatedRemote<
                    mojom::blink::IDBDatabaseCallbacks> database_callbacks,
                const String& name, int64_t version,
                mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
                    transaction_receiver,
                int64_t transaction_id, int32_t priority,
                std::optional<int64_t> shared_connection_id) {
              keep_alive_client = std::move(client);
              run_loop.Quit();
            });

    Persistent<IDBOpenDBRequest> request2 = factory->open(
        scope.GetScriptState(), "db1", 1, scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
    EXPECT_EQ(request2->readyState(), V8IDBRequestReadyState::Enum::kPending);
  }

  // 3. Delete database -> clears pending map and invalidates cache
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, DeleteDatabase(_, String("db1"), _))
        .WillOnce([&]() { run_loop.Quit(); });

    factory->deleteDatabase(scope.GetScriptState(), "db1",
                            scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
  }

  // 4. Start third open request (v1) -> should NOT piggyback (pending cleared)
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 1, _, _, _,
                                       testing::Eq(std::nullopt)))
        .WillOnce([&]() { run_loop.Quit(); });

    Persistent<IDBOpenDBRequest> request3 = factory->open(
        scope.GetScriptState(), "db1", 1, scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
  }

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_, {});
}

TEST_F(IDBRequestTestWithDeduplication, VersionUpgradeFlow) {
  V8TestingScope scope(KURL("https://example.com"));

  MockIDBDatabase mock_database;

  MockIDBTransaction mock_transaction;
  EXPECT_CALL(mock_transaction, Commit(0)).Times(1);

  MockIDBFactory mock_idb_factory;

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_,
      base::BindRepeating(&MockIDBFactory::Bind,
                          base::Unretained(&mock_idb_factory)));

  IDBDatabaseMetadata metadata;
  metadata.name = "db1";
  metadata.version = 2;

  mojo::AssociatedRemote<mojom::blink::IDBFactoryClient> client1_remote;
  mojo::AssociatedRemote<mojom::blink::IDBDatabaseCallbacks>
      database_callbacks_remote;
  int64_t version_change_transaction_id = 0;
  mojo::AssociatedRemote<mojom::blink::IDBFactoryClient> client2_remote;

  EXPECT_CALL(mock_idb_factory,
              Open(_, _, String("db1"), 2, _, _, _, testing::Eq(std::nullopt)))
      .WillOnce(
          [&](mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
                  client,
              mojo::PendingAssociatedRemote<mojom::blink::IDBDatabaseCallbacks>
                  database_callbacks,
              const String& name, int64_t version,
              mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
                  transaction_receiver,
              int64_t transaction_id, int32_t priority,
              std::optional<int64_t> shared_connection_id) {
            client1_remote.Bind(std::move(client));
            database_callbacks_remote.Bind(std::move(database_callbacks));
            version_change_transaction_id = transaction_id;
            mock_transaction.Bind(std::move(transaction_receiver));

            mojo::PendingAssociatedRemote<mojom::blink::IDBDatabase> pending_db;
            mock_database.Bind(pending_db.InitWithNewEndpointAndPassReceiver());

            client1_remote->UpgradeNeeded(std::move(pending_db), 0,
                                          mojom::blink::IDBDataLoss::None,
                                          String(""), metadata);
          });

  Persistent<IDBFactory> factory =
      MakeGarbageCollected<IDBFactory>(scope.GetExecutionContext());

  Persistent<IDBOpenDBRequest> request1;
  Persistent<IDBOpenDBRequest> request2;

  // 1. Start first open request (v2).
  {
    request1 = factory->open(scope.GetScriptState(), "db1", 2,
                             scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    base::RunLoop run_loop;
    request1->addEventListener(
        event_type_names::kUpgradeneeded,
        MakeGarbageCollected<CallbackEventListener>(run_loop.QuitClosure()));
    run_loop.Run();
    // It should be in upgradeneeded state, which sets readyState to DONE.
    EXPECT_EQ(request1->readyState(), V8IDBRequestReadyState::Enum::kDone);
    EXPECT_TRUE(request1->transaction());
  }

  // 2. Start second open request (v2) while upgrade is in progress.
  // It should find the cached connection and share it.
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 2, _, _, _,
                                       testing::Ne(std::nullopt)))
        .WillOnce(
            [&](mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
                    client,
                mojo::PendingAssociatedRemote<
                    mojom::blink::IDBDatabaseCallbacks> database_callbacks,
                const String& name, int64_t version,
                mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
                    transaction_receiver,
                int64_t transaction_id, int32_t priority,
                std::optional<int64_t> shared_connection_id) {
              client2_remote.Bind(std::move(client));
              run_loop.Quit();
            });

    request2 = factory->open(scope.GetScriptState(), "db1", 2,
                             scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
    // It should be pending since we haven't responded to it.
    EXPECT_EQ(request2->readyState(), V8IDBRequestReadyState::Enum::kPending);
  }

  // 2.5 Complete transaction.
  {
    base::RunLoop run_loop;
    request1->transaction()->addEventListener(
        event_type_names::kComplete,
        MakeGarbageCollected<CallbackEventListener>(run_loop.QuitClosure()));
    database_callbacks_remote->Complete(version_change_transaction_id);
    run_loop.Run();
    // The transaction should be complete, and request1's readyState should be
    // reset to PENDING.
    EXPECT_EQ(request1->readyState(), V8IDBRequestReadyState::Enum::kPending);
  }

  // 3. Complete upgrade on request1.
  // Browser sends OpenSuccess with null database.
  {
    base::RunLoop run_loop;
    request1->addEventListener(
        event_type_names::kSuccess,
        MakeGarbageCollected<CallbackEventListener>(run_loop.QuitClosure()));
    client1_remote->OpenSuccess(mojo::NullAssociatedRemote(), metadata);
    run_loop.Run();
    EXPECT_EQ(request1->readyState(), V8IDBRequestReadyState::Enum::kDone);
  }

  // 4. Complete request2.
  // Browser sends OpenSuccess with null database (since it is sharing).
  {
    base::RunLoop run_loop;
    request2->addEventListener(
        event_type_names::kSuccess,
        MakeGarbageCollected<CallbackEventListener>(run_loop.QuitClosure()));
    client2_remote->OpenSuccess(mojo::NullAssociatedRemote(), metadata);
    run_loop.Run();
    EXPECT_EQ(request2->readyState(), V8IDBRequestReadyState::Enum::kDone);
  }

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_, {});
}

TEST_F(IDBRequestTestWithDeduplication, ForcedCloseWithPendingSharedRequest) {
  V8TestingScope scope(KURL("https://example.com"));
  MockIDBFactory mock_idb_factory;

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_,
      base::BindRepeating(&MockIDBFactory::Bind,
                          base::Unretained(&mock_idb_factory)));

  MockIDBDatabase mock_database;
  EXPECT_CALL(mock_database, OnDisconnect()).Times(testing::AnyNumber());

  mojo::AssociatedRemote<mojom::blink::IDBDatabaseCallbacks>
      database_callbacks_remote;
  mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
      keep_alive_client;

  auto* factory = MakeGarbageCollected<IDBFactory>(scope.GetExecutionContext());

  // 1. First open (v1) -> succeeds
  Persistent<IDBOpenDBRequest> request1;
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 1, _, _, _,
                                       testing::Eq(std::nullopt)))
        .WillOnce(
            [&](mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
                    client,
                mojo::PendingAssociatedRemote<
                    mojom::blink::IDBDatabaseCallbacks> database_callbacks,
                const String& name, int64_t version,
                mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
                    transaction_receiver,
                int64_t transaction_id, int32_t priority,
                std::optional<int64_t> shared_connection_id) {
              mojo::AssociatedRemote<mojom::blink::IDBFactoryClient>
                  client_remote(std::move(client));
              database_callbacks_remote.Bind(std::move(database_callbacks));
              mojo::PendingAssociatedRemote<mojom::blink::IDBDatabase>
                  pending_db;
              mock_database.Bind(
                  pending_db.InitWithNewEndpointAndPassReceiver());
              IDBDatabaseMetadata metadata;
              metadata.name = name;
              metadata.version = version;
              client_remote->OpenSuccess(std::move(pending_db), metadata);
              client_remote.FlushForTesting();
              run_loop.Quit();
            });

    request1 = factory->open(scope.GetScriptState(), "db1", 1,
                             scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
    EXPECT_EQ(request1->readyState(), V8IDBRequestReadyState::Enum::kDone);
  }

  // 2. Second open (v1) -> should share -> Open(v1, shared)
  //    We don't respond to it, so it remains pending.
  Persistent<IDBOpenDBRequest> request2;
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 1, _, _, _,
                                       testing::Ne(std::nullopt)))
        .WillOnce(
            [&](mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
                    client,
                mojo::PendingAssociatedRemote<
                    mojom::blink::IDBDatabaseCallbacks> database_callbacks,
                const String& name, int64_t version,
                mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
                    transaction_receiver,
                int64_t transaction_id, int32_t priority,
                std::optional<int64_t> shared_connection_id) {
              keep_alive_client = std::move(client);
              run_loop.Quit();
            });

    request2 = factory->open(scope.GetScriptState(), "db1", 1,
                             scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
    EXPECT_EQ(request2->readyState(), V8IDBRequestReadyState::Enum::kPending);
  }

  // 3. Get shared connection and verify pending sharing count.
  SharedIDBDatabaseConnection* shared_connection =
      request1->ResultAsAny()->IdbDatabase()->shared_connection_for_testing();
  ASSERT_TRUE(shared_connection);
  EXPECT_EQ(shared_connection->pending_sharing_count(), 1);

  // 4. Force close the first connection.
  // This should NOT crash even though request2 is still pending
  // (pending_sharing_count_ > 0).
  {
    base::RunLoop run_loop;
    request1->ResultAsAny()->IdbDatabase()->addEventListener(
        event_type_names::kClose,
        MakeGarbageCollected<CallbackEventListener>(run_loop.QuitClosure()));
    database_callbacks_remote->ForcedClose();
    run_loop.Run();
  }

  // After ForcedClose, request1's connection is closed, but shared_connection
  // is still alive because request2 is pending.
  // pending_sharing_count should still be 1.
  EXPECT_EQ(shared_connection->pending_sharing_count(), 1);

  // 5. Fail the second request (simulate browser behavior on deletion/force
  // close). This should decrement pending sharing count to 0 and trigger
  // MaybeClose.
  {
    base::RunLoop run_loop;
    request2->addEventListener(
        event_type_names::kError,
        MakeGarbageCollected<CallbackEventListener>(run_loop.QuitClosure()));
    keep_alive_client.reset();  // Drops the pipe, triggering IDBFactoryClient
                                // destructor -> Error.
    run_loop.Run();
  }

  // Now pending sharing count should be 0.
  EXPECT_EQ(shared_connection->pending_sharing_count(), 0);
  // And it should be disconnected.
  EXPECT_FALSE(shared_connection->is_bound());

  // Clean up binder.
  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_, {});
}

TEST_F(IDBRequestTestWithDeduplication, ConcurrentPendingRequestsSuccess) {
  V8TestingScope scope(KURL("https://example.com"));
  MockIDBFactory mock_idb_factory;

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_,
      base::BindRepeating(&MockIDBFactory::Bind,
                          base::Unretained(&mock_idb_factory)));

  auto* factory = MakeGarbageCollected<IDBFactory>(scope.GetExecutionContext());

  mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient> client1;
  mojo::AssociatedRemote<mojom::blink::IDBDatabaseCallbacks>
      database_callbacks_remote1;
  mojo::PendingAssociatedRemote<mojom::blink::IDBDatabaseCallbacks>
      callbacks_remote1;

  mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient> client2;
  mojo::AssociatedRemote<mojom::blink::IDBDatabaseCallbacks>
      database_callbacks_remote2;
  mojo::PendingAssociatedRemote<mojom::blink::IDBDatabaseCallbacks>
      callbacks_remote2;

  // 1. Start primary request
  Persistent<IDBOpenDBRequest> request1;
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 1, _, _, _,
                                       testing::Eq(std::nullopt)))
        .WillOnce(
            [&](mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
                    client,
                mojo::PendingAssociatedRemote<
                    mojom::blink::IDBDatabaseCallbacks> callbacks,
                const String& name, int64_t version,
                mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
                    transaction_receiver,
                int64_t transaction_id, int32_t priority,
                std::optional<int64_t> shared_connection_id) {
              client1 = std::move(client);
              callbacks_remote1 = std::move(callbacks);
              run_loop.Quit();
            });

    request1 = factory->open(scope.GetScriptState(), "db1", 1,
                             scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
    EXPECT_EQ(request1->readyState(), V8IDBRequestReadyState::Enum::kPending);
  }

  // 2. Start shared request
  Persistent<IDBOpenDBRequest> request2;
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 1, _, _, _,
                                       testing::Ne(std::nullopt)))
        .WillOnce(
            [&](mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
                    client,
                mojo::PendingAssociatedRemote<
                    mojom::blink::IDBDatabaseCallbacks> callbacks,
                const String& name, int64_t version,
                mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
                    transaction_receiver,
                int64_t transaction_id, int32_t priority,
                std::optional<int64_t> shared_connection_id) {
              client2 = std::move(client);
              callbacks_remote2 = std::move(callbacks);
              run_loop.Quit();
            });

    request2 = factory->open(scope.GetScriptState(), "db1", 1,
                             scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
    EXPECT_EQ(request2->readyState(), V8IDBRequestReadyState::Enum::kPending);
  }

  // Bind database callbacks remotes so they don't disconnect.
  database_callbacks_remote1.Bind(std::move(callbacks_remote1));
  database_callbacks_remote2.Bind(std::move(callbacks_remote2));

  // 3. Succeed primary request
  MockIDBDatabase mock_database1;
  mojo::AssociatedRemote<mojom::blink::IDBDatabase> database_remote1;
  mock_database1.Bind(database_remote1.BindNewEndpointAndPassReceiver());

  {
    base::RunLoop run_loop;
    request1->addEventListener(
        event_type_names::kSuccess,
        MakeGarbageCollected<CallbackEventListener>(run_loop.QuitClosure()));

    // Simulate browser sending success
    mojo::AssociatedRemote<mojom::blink::IDBFactoryClient> client_remote(
        std::move(client1));
    IDBDatabaseMetadata metadata;
    metadata.name = "db1";
    metadata.version = 1;
    client_remote->OpenSuccess(database_remote1.Unbind(), metadata);
    client_remote.FlushForTesting();
    run_loop.Run();
    EXPECT_EQ(request1->readyState(), V8IDBRequestReadyState::Enum::kDone);
  }

  // 4. Succeed shared request (with null database remote)
  {
    base::RunLoop run_loop;
    request2->addEventListener(
        event_type_names::kSuccess,
        MakeGarbageCollected<CallbackEventListener>(run_loop.QuitClosure()));

    // Simulate browser sending success with null database
    mojo::AssociatedRemote<mojom::blink::IDBFactoryClient> client_remote(
        std::move(client2));
    IDBDatabaseMetadata metadata;
    metadata.name = "db1";
    metadata.version = 1;
    client_remote->OpenSuccess({}, metadata);
    client_remote.FlushForTesting();
    run_loop.Run();
    EXPECT_EQ(request2->readyState(), V8IDBRequestReadyState::Enum::kDone);
  }

  // 5. Verify both have database and share the same connection
  IDBDatabase* db1 = request1->ResultAsAny()->IdbDatabase();
  IDBDatabase* db2 = request2->ResultAsAny()->IdbDatabase();
  ASSERT_TRUE(db1);
  ASSERT_TRUE(db2);
  EXPECT_NE(db1, db2);  // Different frontends
  EXPECT_EQ(db1->shared_connection_for_testing(),
            db2->shared_connection_for_testing());  // Same backend connection

  // Clean up binder.
  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_, {});
}

TEST_F(IDBRequestTestWithDeduplication,
       PrimaryRequestFailurePromotesSharedRequest) {
  V8TestingScope scope(KURL("https://example.com"));
  MockIDBFactory mock_idb_factory;

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_,
      base::BindRepeating(&MockIDBFactory::Bind,
                          base::Unretained(&mock_idb_factory)));

  auto* factory = MakeGarbageCollected<IDBFactory>(scope.GetExecutionContext());

  mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient> client1;
  mojo::AssociatedRemote<mojom::blink::IDBDatabaseCallbacks>
      database_callbacks_remote1;
  mojo::PendingAssociatedRemote<mojom::blink::IDBDatabaseCallbacks>
      callbacks_remote1;

  mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient> client2;
  mojo::AssociatedRemote<mojom::blink::IDBDatabaseCallbacks>
      database_callbacks_remote2;
  mojo::PendingAssociatedRemote<mojom::blink::IDBDatabaseCallbacks>
      callbacks_remote2;

  mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient> client3;
  mojo::AssociatedRemote<mojom::blink::IDBDatabaseCallbacks>
      database_callbacks_remote3;
  mojo::PendingAssociatedRemote<mojom::blink::IDBDatabaseCallbacks>
      callbacks_remote3;

  // 1. Start primary request (R1, version 1)
  Persistent<IDBOpenDBRequest> request1;
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 1, _, _, _,
                                       testing::Eq(std::nullopt)))
        .WillOnce(
            [&](mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
                    client,
                mojo::PendingAssociatedRemote<
                    mojom::blink::IDBDatabaseCallbacks> callbacks,
                const String& name, int64_t version,
                mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
                    transaction_receiver,
                int64_t transaction_id, int32_t priority,
                std::optional<int64_t> shared_connection_id) {
              client1 = std::move(client);
              callbacks_remote1 = std::move(callbacks);
              run_loop.Quit();
            });

    request1 = factory->open(scope.GetScriptState(), "db1", 1,
                             scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
    EXPECT_EQ(request1->readyState(), V8IDBRequestReadyState::Enum::kPending);
  }

  // 2. Start first shared request (R2, kNoVersion) -> piggybacks on R1
  Persistent<IDBOpenDBRequest> request2;
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory,
                Open(_, _, String("db1"), IDBDatabaseMetadata::kNoVersion, _, _,
                     _, testing::Ne(std::nullopt)))
        .WillOnce(
            [&](mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
                    client,
                mojo::PendingAssociatedRemote<
                    mojom::blink::IDBDatabaseCallbacks> callbacks,
                const String& name, int64_t version,
                mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
                    transaction_receiver,
                int64_t transaction_id, int32_t priority,
                std::optional<int64_t> shared_connection_id) {
              client2 = std::move(client);
              callbacks_remote2 = std::move(callbacks);
              run_loop.Quit();
            });

    request2 =
        factory->open(scope.GetScriptState(), "db1", scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
    EXPECT_EQ(request2->readyState(), V8IDBRequestReadyState::Enum::kPending);
  }

  // 3. Start second shared request (R3, kNoVersion) -> piggybacks on R1
  Persistent<IDBOpenDBRequest> request3;
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory,
                Open(_, _, String("db1"), IDBDatabaseMetadata::kNoVersion, _, _,
                     _, testing::Ne(std::nullopt)))
        .WillOnce(
            [&](mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
                    client,
                mojo::PendingAssociatedRemote<
                    mojom::blink::IDBDatabaseCallbacks> callbacks,
                const String& name, int64_t version,
                mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
                    transaction_receiver,
                int64_t transaction_id, int32_t priority,
                std::optional<int64_t> shared_connection_id) {
              client3 = std::move(client);
              callbacks_remote3 = std::move(callbacks);
              run_loop.Quit();
            });

    request3 =
        factory->open(scope.GetScriptState(), "db1", scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
    EXPECT_EQ(request3->readyState(), V8IDBRequestReadyState::Enum::kPending);
  }

  // Bind database callbacks remotes so they don't disconnect.
  database_callbacks_remote1.Bind(std::move(callbacks_remote1));
  database_callbacks_remote2.Bind(std::move(callbacks_remote2));
  database_callbacks_remote3.Bind(std::move(callbacks_remote3));

  // 4. Fail primary request (R1)
  {
    base::RunLoop run_loop;
    request1->addEventListener(
        event_type_names::kError,
        MakeGarbageCollected<CallbackEventListener>(run_loop.QuitClosure()));

    // Simulate browser sending error
    mojo::AssociatedRemote<mojom::blink::IDBFactoryClient> client_remote(
        std::move(client1));
    client_remote->Error(mojom::blink::IDBException::kAbortError, "Aborted");
    client_remote.FlushForTesting();
    run_loop.Run();
    EXPECT_EQ(request1->readyState(), V8IDBRequestReadyState::Enum::kDone);
    NonThrowableExceptionState exception_state;
    DOMException* error = request1->error(exception_state);
    ASSERT_NE(error, nullptr);
    EXPECT_EQ(error->name(), "AbortError");
  }

  // At this point:
  // R1 failed.
  // R2 should have been promoted to primary.
  // R3 should have been transferred to R2's shared_requests_.
  // We can't easily assert R2 is primary in factory directly, but we can verify
  // it by succeeding R2 and then R3.

  // 5. Succeed R2 (now primary in browser/renderer) with a valid connection
  MockIDBDatabase mock_database2;
  mojo::AssociatedRemote<mojom::blink::IDBDatabase> database_remote2;
  mock_database2.Bind(database_remote2.BindNewEndpointAndPassReceiver());

  {
    base::RunLoop run_loop;
    request2->addEventListener(
        event_type_names::kSuccess,
        MakeGarbageCollected<CallbackEventListener>(run_loop.QuitClosure()));

    // Simulate browser sending success with connection
    mojo::AssociatedRemote<mojom::blink::IDBFactoryClient> client_remote(
        std::move(client2));
    IDBDatabaseMetadata metadata;
    metadata.name = "db1";
    metadata.version = 1;
    client_remote->OpenSuccess(database_remote2.Unbind(), metadata);
    client_remote.FlushForTesting();
    run_loop.Run();
    EXPECT_EQ(request2->readyState(), V8IDBRequestReadyState::Enum::kDone);
  }

  // R2 success should have created the shared connection and bound R3 to it.
  // R3 should now have shared_connection_target_ set.

  // 6. Succeed R3 (shared) with null database remote
  {
    base::RunLoop run_loop;
    request3->addEventListener(
        event_type_names::kSuccess,
        MakeGarbageCollected<CallbackEventListener>(run_loop.QuitClosure()));

    // Simulate browser sending success without connection (sharing R2's
    // connection)
    mojo::AssociatedRemote<mojom::blink::IDBFactoryClient> client_remote(
        std::move(client3));
    IDBDatabaseMetadata metadata;
    metadata.name = "db1";
    metadata.version = 1;
    client_remote->OpenSuccess(mojo::NullAssociatedRemote(), metadata);
    client_remote.FlushForTesting();
    run_loop.Run();
    EXPECT_EQ(request3->readyState(), V8IDBRequestReadyState::Enum::kDone);
  }

  // 7. Verify both have database and share the same connection
  IDBDatabase* db2 = request2->ResultAsAny()->IdbDatabase();
  IDBDatabase* db3 = request3->ResultAsAny()->IdbDatabase();
  ASSERT_TRUE(db2);
  ASSERT_TRUE(db3);
  EXPECT_NE(db2, db3);  // Different frontends
  EXPECT_EQ(db2->shared_connection_for_testing(),
            db3->shared_connection_for_testing());  // Same backend connection

  // Clean up binder.
  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_, {});
}

// Regression test for crbug.com/548715588: Context destruction while shared
// requests are pending should not promote requests or leave dangling state.
TEST_F(IDBRequestTestWithDeduplication,
       ContextDestroyedWithPendingSharedRequests) {
  V8TestingScope scope(KURL("https://example.com"));
  auto* factory = MakeGarbageCollected<IDBFactory>(scope.GetExecutionContext());

  MockIDBFactory mock_idb_factory;
  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_,
      BindRepeating(&MockIDBFactory::Bind, Unretained(&mock_idb_factory)));

  // 1. Primary request R1
  mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient> client1;
  mojo::PendingAssociatedRemote<mojom::blink::IDBDatabaseCallbacks>
      callbacks_remote1;
  Persistent<IDBOpenDBRequest> request1;
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 1, _, _, _,
                                       testing::Eq(std::nullopt)))
        .WillOnce(
            [&](mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
                    client,
                mojo::PendingAssociatedRemote<
                    mojom::blink::IDBDatabaseCallbacks> callbacks,
                const String& name, int64_t version,
                mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
                    transaction_receiver,
                int64_t transaction_id, int32_t priority,
                std::optional<int64_t> shared_connection_id) {
              client1 = std::move(client);
              callbacks_remote1 = std::move(callbacks);
              run_loop.Quit();
            });

    request1 = factory->open(scope.GetScriptState(), "db1", 1,
                             scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
    EXPECT_EQ(request1->readyState(), V8IDBRequestReadyState::Enum::kPending);
  }

  // 2. Shared requests R2 and R3
  mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient> client2;
  mojo::PendingAssociatedRemote<mojom::blink::IDBDatabaseCallbacks>
      callbacks_remote2;
  Persistent<IDBOpenDBRequest> request2;
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory,
                Open(_, _, String("db1"), IDBDatabaseMetadata::kNoVersion, _, _,
                     _, testing::Ne(std::nullopt)))
        .WillOnce(
            [&](mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
                    client,
                mojo::PendingAssociatedRemote<
                    mojom::blink::IDBDatabaseCallbacks> callbacks,
                const String& name, int64_t version,
                mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
                    transaction_receiver,
                int64_t transaction_id, int32_t priority,
                std::optional<int64_t> shared_connection_id) {
              client2 = std::move(client);
              callbacks_remote2 = std::move(callbacks);
              run_loop.Quit();
            });

    request2 =
        factory->open(scope.GetScriptState(), "db1", scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
    EXPECT_EQ(request2->readyState(), V8IDBRequestReadyState::Enum::kPending);
  }

  mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient> client3;
  mojo::PendingAssociatedRemote<mojom::blink::IDBDatabaseCallbacks>
      callbacks_remote3;
  Persistent<IDBOpenDBRequest> request3;
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory,
                Open(_, _, String("db1"), IDBDatabaseMetadata::kNoVersion, _, _,
                     _, testing::Ne(std::nullopt)))
        .WillOnce(
            [&](mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
                    client,
                mojo::PendingAssociatedRemote<
                    mojom::blink::IDBDatabaseCallbacks> callbacks,
                const String& name, int64_t version,
                mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
                    transaction_receiver,
                int64_t transaction_id, int32_t priority,
                std::optional<int64_t> shared_connection_id) {
              client3 = std::move(client);
              callbacks_remote3 = std::move(callbacks);
              run_loop.Quit();
            });

    request3 =
        factory->open(scope.GetScriptState(), "db1", scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
    EXPECT_EQ(request3->readyState(), V8IDBRequestReadyState::Enum::kPending);
  }

  // 3. Destroy execution context. This invokes ContextDestroyed() on all
  // observers. With the fix, requests are not promoted and all in-flight state
  // is cleanly cleared without triggering any CHECKs on destruction.
  scope.GetExecutionContext()->NotifyContextDestroyed();

  // Clean up binder.
  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_, {});
}

// Regression test for crbug.com/550240487: When an open request is
// optimistically bound to a cached connection, but the browser triggers an
// upgrade, the request must rebind to the new upgrade connection without
// crashing on CHECK(!shared_connection_target_).
TEST_F(IDBRequestTestWithDeduplication,
       UpgradeNeededAfterOptimisticBindToCachedConnection) {
  V8TestingScope scope(KURL("https://example.com"));
  MockIDBFactory mock_idb_factory;

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_,
      base::BindRepeating(&MockIDBFactory::Bind,
                          base::Unretained(&mock_idb_factory)));

  MockIDBDatabase mock_database1;
  EXPECT_CALL(mock_database1, OnDisconnect()).Times(testing::AnyNumber());
  MockIDBDatabase mock_database2;
  EXPECT_CALL(mock_database2, OnDisconnect()).Times(testing::AnyNumber());

  mojo::AssociatedRemote<mojom::blink::IDBDatabaseCallbacks>
      database_callbacks_remote1;
  mojo::AssociatedRemote<mojom::blink::IDBDatabaseCallbacks>
      database_callbacks_remote2;

  auto* factory = MakeGarbageCollected<IDBFactory>(scope.GetExecutionContext());

  // 1. First open (v1) -> succeeds and is cached in factory.
  Persistent<IDBOpenDBRequest> request1;
  {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_idb_factory, Open(_, _, String("db1"), 1, _, _, _,
                                       testing::Eq(std::nullopt)))
        .WillOnce(
            [&](mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
                    client,
                mojo::PendingAssociatedRemote<
                    mojom::blink::IDBDatabaseCallbacks> database_callbacks,
                const String& name, int64_t version,
                mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
                    transaction_receiver,
                int64_t transaction_id, int32_t priority,
                std::optional<int64_t> shared_connection_id) {
              mojo::AssociatedRemote<mojom::blink::IDBFactoryClient>
                  client_remote(std::move(client));
              database_callbacks_remote1.Bind(std::move(database_callbacks));
              mojo::PendingAssociatedRemote<mojom::blink::IDBDatabase>
                  pending_db;
              mock_database1.Bind(
                  pending_db.InitWithNewEndpointAndPassReceiver());
              IDBDatabaseMetadata metadata;
              metadata.name = name;
              metadata.version = version;
              client_remote->OpenSuccess(std::move(pending_db), metadata);
              client_remote.FlushForTesting();
              run_loop.Quit();
            });

    request1 = factory->open(scope.GetScriptState(), "db1", 1,
                             scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());
    run_loop.Run();
    EXPECT_EQ(request1->readyState(), V8IDBRequestReadyState::Enum::kDone);
  }

  // 2. Second open (kNoVersion) -> optimistically binds to cached v1
  // connection.
  //    Browser responds with UpgradeNeeded (e.g. database needs upgrade to v2).
  mojo::AssociatedRemote<mojom::blink::IDBFactoryClient> client2_remote;
  int64_t version_change_transaction_id = 0;
  Persistent<IDBOpenDBRequest> request2;
  {
    EXPECT_CALL(mock_idb_factory,
                Open(_, _, String("db1"), IDBDatabaseMetadata::kNoVersion, _, _,
                     _, testing::Ne(std::nullopt)))
        .WillOnce(
            [&](mojo::PendingAssociatedRemote<mojom::blink::IDBFactoryClient>
                    client,
                mojo::PendingAssociatedRemote<
                    mojom::blink::IDBDatabaseCallbacks> database_callbacks,
                const String& name, int64_t version,
                mojo::PendingAssociatedReceiver<mojom::blink::IDBTransaction>
                    transaction_receiver,
                int64_t transaction_id, int32_t priority,
                std::optional<int64_t> shared_connection_id) {
              client2_remote.Bind(std::move(client));
              database_callbacks_remote2.Bind(std::move(database_callbacks));
              version_change_transaction_id = transaction_id;

              mojo::PendingAssociatedRemote<mojom::blink::IDBDatabase>
                  pending_db;
              mock_database2.Bind(
                  pending_db.InitWithNewEndpointAndPassReceiver());
              IDBDatabaseMetadata metadata;
              metadata.name = name;
              metadata.version = 2;
              client2_remote->UpgradeNeeded(
                  std::move(pending_db), /*old_version=*/1,
                  mojom::blink::IDBDataLoss::None, String(""), metadata);
            });

    request2 =
        factory->open(scope.GetScriptState(), "db1", scope.GetExceptionState());
    ASSERT_TRUE(!scope.GetExceptionState().HadException());

    base::RunLoop run_loop;
    request2->addEventListener(
        event_type_names::kUpgradeneeded,
        MakeGarbageCollected<CallbackEventListener>(run_loop.QuitClosure()));
    run_loop.Run();
    EXPECT_EQ(request2->readyState(), V8IDBRequestReadyState::Enum::kDone);
    EXPECT_TRUE(request2->transaction());
  }

  // 3. Complete the versionchange transaction.
  {
    base::RunLoop run_loop;
    request2->transaction()->addEventListener(
        event_type_names::kComplete,
        MakeGarbageCollected<CallbackEventListener>(run_loop.QuitClosure()));
    database_callbacks_remote2->Complete(version_change_transaction_id);
    run_loop.Run();
    EXPECT_EQ(request2->readyState(), V8IDBRequestReadyState::Enum::kPending);
  }

  // 4. Complete upgrade for request2 with OpenSuccess.
  {
    base::RunLoop run_loop;
    request2->addEventListener(
        event_type_names::kSuccess,
        MakeGarbageCollected<CallbackEventListener>(run_loop.QuitClosure()));
    IDBDatabaseMetadata metadata;
    metadata.name = "db1";
    metadata.version = 2;
    client2_remote->OpenSuccess(mojo::NullAssociatedRemote(), metadata);
    run_loop.Run();
    EXPECT_EQ(request2->readyState(), V8IDBRequestReadyState::Enum::kDone);
  }

  scope.GetExecutionContext()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::IDBFactory::Name_, {});
}

}  // namespace blink
