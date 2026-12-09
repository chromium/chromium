// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdint>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/buckets/bucket_manager_host.mojom-blink.h"
#include "third_party/blink/public/mojom/cache_storage/cache_storage.mojom-blink-test-utils.h"
#include "third_party/blink/public/mojom/cache_storage/cache_storage.mojom-blink.h"
#include "third_party/blink/public/mojom/quota/quota_manager_host.mojom-blink-test-utils.h"
#include "third_party/blink/public/mojom/quota/quota_manager_host.mojom-blink.h"
#include "third_party/blink/public/mojom/quota/quota_types.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/web_isolated_world_info.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_exception.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_request_usvstring.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_multi_cache_query_options.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/fetch/global_fetch.h"
#include "third_party/blink/renderer/core/fetch/response.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/navigator.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/modules/buckets/storage_bucket.h"
#include "third_party/blink/renderer/modules/cache_storage/cache.h"
#include "third_party/blink/renderer/modules/cache_storage/cache_storage.h"
#include "third_party/blink/renderer/modules/cache_storage/global_cache_storage.h"
#include "third_party/blink/renderer/modules/file_system_access/file_system_directory_handle.h"
#include "third_party/blink/renderer/modules/indexeddb/global_indexed_db.h"
#include "third_party/blink/renderer/modules/indexeddb/idb_factory.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-primitive.h"

namespace blink {
namespace {

constexpr int32_t kAllowedWorldId = 31;
constexpr int32_t kBlockedWorldId = 32;

class ScopedResetIsolatedWorldInfo {
 public:
  explicit ScopedResetIsolatedWorldInfo(int32_t world_id)
      : world_id_(world_id) {}
  ~ScopedResetIsolatedWorldInfo() {
    SetIsolatedWorldInfo(world_id_, WebIsolatedWorldInfo());
    ClearIsolatedWorldRestrictionForTesting(world_id_);
  }

 private:
  int32_t world_id_;
};

class FakeCacheStorage final
    : public mojom::blink::CacheStorageInterceptorForTesting {
 public:
  mojom::blink::CacheStorage* GetForwardingInterface() override {
    NOTREACHED();
  }

  void Keys(int64_t trace_id, KeysCallback callback) override {
    ++keys_count_;
    std::move(callback).Run(Vector<String>({"bucket-cache"}));
  }

  int keys_count() const { return keys_count_; }

 private:
  int keys_count_ = 0;
};

class FakeQuotaManagerHost final
    : public mojom::blink::QuotaManagerHostInterceptorForTesting {
 public:
  mojom::blink::QuotaManagerHost* GetForwardingInterface() override {
    NOTREACHED();
  }

  void QueryStorageUsageAndQuota(
      QueryStorageUsageAndQuotaCallback callback) override {
    ++query_count_;
    std::move(callback).Run(mojom::blink::QuotaStatusCode::kOk, 1234, 5678,
                            mojom::blink::UsageBreakdown::New());
  }

  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.reset();
    receiver_.Bind(mojo::PendingReceiver<mojom::blink::QuotaManagerHost>(
        std::move(handle)));
  }

  int query_count() const { return query_count_; }

 private:
  int query_count_ = 0;
  mojo::Receiver<mojom::blink::QuotaManagerHost> receiver_{this};
};

class IsolatedWorldStorageApisTest : public SimTest {
 protected:
  void SetUp() override {
    SimTest::SetUp();
    SimRequest request("https://example.com/test.html", "text/html");
    LoadURL("https://example.com/test.html");
    request.Complete("<!doctype html><body>ok</body>");
    GetDocument().GetFrame()->GetSettings()->SetScriptEnabled(true);
  }

  String EvalMainWorld(const char* script) {
    v8::Isolate* isolate =
        ToScriptStateForMainWorld(GetDocument().GetFrame())->GetIsolate();
    v8::HandleScope scope(isolate);
    v8::Local<v8::Value> val = MainFrame().ExecuteScriptAndReturnValue(
        WebScriptSource(WebString::FromUtf8(script)));
    if (val.IsEmpty() || !val->IsString()) {
      return String();
    }
    return ToCoreString(isolate, val.As<v8::String>());
  }

  String EvalIsolatedWorld(int32_t world_id, const char* script) {
    v8::Isolate* isolate =
        ToScriptStateForMainWorld(GetDocument().GetFrame())->GetIsolate();
    v8::HandleScope scope(isolate);
    v8::Local<v8::Value> val =
        MainFrame().ExecuteScriptInIsolatedWorldAndReturnValue(
            world_id, WebScriptSource(WebString::FromUtf8(script)),
            BackForwardCacheAware::kAllow);
    if (val.IsEmpty() || !val->IsString()) {
      return String();
    }
    return ToCoreString(isolate, val.As<v8::String>());
  }
};

TEST_F(IsolatedWorldStorageApisTest, IndexedDbBlockedAndNoUnhandledRejection) {
  ScopedResetIsolatedWorldInfo reset_blocked(kBlockedWorldId);
  WebIsolatedWorldInfo info;
  info.is_restricted = true;
  SetIsolatedWorldInfo(kBlockedWorldId, info);

  auto check_blocked_idb = [&]() {
    EXPECT_EQ(
        EvalIsolatedWorld(
            kBlockedWorldId,
            "(() => {"
            "  const run = fn => { try { fn(); return 'ok'; } "
            "    catch (e) { return e.name + ':' + e.message; } };"
            "  return [run(() => indexedDB.open('db', 1)), "
            "          run(() => indexedDB.deleteDatabase('db'))].join('|');"
            "})()"),
        "SecurityError:Failed to execute 'open' on 'IDBFactory': "
        "IndexedDB is disabled in this isolated world.|"
        "SecurityError:Failed to execute 'deleteDatabase' on 'IDBFactory': "
        "IndexedDB is disabled in this isolated world.");

    // Catching `indexedDB.databases()` must reject with SecurityError and must
    // NOT emit a spurious `unhandledrejection` from an orphaned resolver.
    EvalIsolatedWorld(kBlockedWorldId,
                      "window._unhandledCount = 0;"
                      "window._dbResult = 'pending';"
                      "window.addEventListener('unhandledrejection', () => {"
                      "  window._unhandledCount++;"
                      "});"
                      "indexedDB.databases().then("
                      "  () => { window._dbResult = 'allowed'; },"
                      "  e => { window._dbResult = e.name + ':' + e.message; }"
                      ");");
    test::RunPendingTasks();
    EXPECT_EQ(EvalIsolatedWorld(
                  kBlockedWorldId,
                  "window._dbResult + '|' + String(window._unhandledCount)"),
              "SecurityError:Failed to execute 'databases' on 'IDBFactory': "
              "IndexedDB is disabled in this isolated world.|0");
  };

  check_blocked_idb();
  // `kIndexedDBRead` stands in for a second [Measure], so it is counted
  // regardless of the isolated-world rejection.
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kIndexedDBRead));

  // DevTools `CloseConnectionsAndDeleteDatabase` must continue working even
  // when invoked while a blocked isolated world context is on the stack, and
  // warming `IDBFactory::allowed_` via main-world use must not unlock the
  // blocked isolated world.
  LocalFrame* frame = GetDocument().GetFrame();
  ScriptState* main_state = ToScriptStateForMainWorld(frame);
  ScriptState* blocked_state =
      ToScriptState(frame, *DOMWrapperWorld::EnsureIsolatedWorld(
                               main_state->GetIsolate(), kBlockedWorldId));
  IDBFactory* factory = GlobalIndexedDB::indexedDB(*frame->DomWindow());
  ASSERT_NE(factory, nullptr);
  {
    ScriptState::Scope scope(blocked_state);
    DummyExceptionStateForTesting ec;
    EXPECT_NE(factory->CloseConnectionsAndDeleteDatabase(main_state, "db", ec),
              nullptr);
    EXPECT_FALSE(ec.HadException());
  }
  test::RunPendingTasks();

  // Re-verify blocked world AFTER main-world access warmed `IDBFactory`.
  check_blocked_idb();
}

TEST_F(IsolatedWorldStorageApisTest,
       CacheStorageGetterAndOperationsBlockedAcrossOrders) {
  ScopedResetIsolatedWorldInfo reset_allowed(kAllowedWorldId);
  ScopedResetIsolatedWorldInfo reset_blocked(kBlockedWorldId);
  WebIsolatedWorldInfo info;
  info.is_restricted = true;
  SetIsolatedWorldInfo(kBlockedWorldId, info);

  // Blocked world accesses `window.caches` BEFORE main world: denied by the
  // isolated-world gate itself (distinct from the SimTest empty broker check).
  EXPECT_EQ(
      EvalIsolatedWorld(kBlockedWorldId,
                        "(() => { try { void window.caches; return 'ok'; } "
                        "catch (e) { return e.name + ':' + e.message; } })()"),
      "SecurityError:Failed to read the 'caches' property from 'Window': "
      "Cache storage is disabled in this isolated world.");

  // `CanCreateCacheStorage()` remains a pure origin check, while
  // `GlobalCacheStorage::caches()` enforces the isolated-world gate before
  // reaching the SimTest empty browser interface broker check.
  LocalFrame* frame = GetDocument().GetFrame();
  LocalDOMWindow* window = frame->DomWindow();
  ScriptState* main_state = ToScriptStateForMainWorld(frame);
  ScriptState* allowed_state =
      ToScriptState(frame, *DOMWrapperWorld::EnsureIsolatedWorld(
                               main_state->GetIsolate(), kAllowedWorldId));
  ScriptState* blocked_state =
      ToScriptState(frame, *DOMWrapperWorld::EnsureIsolatedWorld(
                               main_state->GetIsolate(), kBlockedWorldId));
  {
    DummyExceptionStateForTesting ec;
    EXPECT_TRUE(GlobalCacheStorage::CanCreateCacheStorage(window, ec));
    EXPECT_FALSE(ec.HadException());
  }
  {
    ScriptState::Scope scope(main_state);
    DummyExceptionStateForTesting ec;
    EXPECT_EQ(GlobalCacheStorage::caches(main_state, *window, ec), nullptr);
    EXPECT_EQ(ec.CodeAs<DOMExceptionCode>(), DOMExceptionCode::kSecurityError);
    EXPECT_EQ(ec.Message(),
              "Cache storage isn't available on detached context. No browser "
              "interface broker.");
  }
  {
    ScriptState::Scope scope(allowed_state);
    DummyExceptionStateForTesting ec;
    EXPECT_EQ(GlobalCacheStorage::caches(allowed_state, *window, ec), nullptr);
    EXPECT_EQ(ec.CodeAs<DOMExceptionCode>(), DOMExceptionCode::kSecurityError);
    EXPECT_EQ(ec.Message(),
              "Cache storage isn't available on detached context. No browser "
              "interface broker.");
  }
  {
    ScriptState::Scope scope(blocked_state);
    DummyExceptionStateForTesting ec;
    EXPECT_EQ(GlobalCacheStorage::caches(blocked_state, *window, ec), nullptr);
    EXPECT_EQ(ec.CodeAs<DOMExceptionCode>(), DOMExceptionCode::kSecurityError);
    EXPECT_EQ(ec.Message(),
              "Cache storage is disabled in this isolated world.");
  }

  // Direct `CacheStorage` operations (simulating a handle obtained via
  // `StorageAccessHandle.caches` or `StorageBucket.caches`) must reject with
  // SecurityError when invoked from a blocked isolated world, both before and
  // after main-world use warms `CacheStorage::allowed_`, with zero backend IPCs
  // from blocked calls.
  FakeCacheStorage fake_cache_storage;
  mojo::Receiver<mojom::blink::CacheStorage> cache_receiver(
      &fake_cache_storage);
  auto* cache_storage = MakeGarbageCollected<CacheStorage>(
      window, GlobalFetch::ScopedFetcher::From(*window),
      cache_receiver.BindNewPipeAndPassRemote());
  auto assert_blocked_cache_ops = [&]() {
    ScriptState::Scope scope(blocked_state);
    auto assert_rejected = [&](auto promise) {
      ScriptPromiseTester tester(blocked_state, promise);
      tester.WaitUntilSettled();
      EXPECT_TRUE(tester.IsRejected());
      DOMException* err = V8DOMException::ToWrappable(
          blocked_state->GetIsolate(), tester.Value().V8Value());
      ASSERT_NE(err, nullptr);
      EXPECT_EQ(err->name(), "SecurityError");
      EXPECT_EQ(err->message(),
                "Cache storage is disabled in this isolated world.");
    };
    {
      DummyExceptionStateForTesting ec;
      assert_rejected(cache_storage->keys(blocked_state, ec));
      EXPECT_FALSE(ec.HadException());
    }
    {
      DummyExceptionStateForTesting ec;
      assert_rejected(cache_storage->open(blocked_state, "c", ec));
      EXPECT_FALSE(ec.HadException());
    }
    {
      DummyExceptionStateForTesting ec;
      assert_rejected(cache_storage->has(blocked_state, "c", ec));
      EXPECT_FALSE(ec.HadException());
    }
    {
      DummyExceptionStateForTesting ec;
      assert_rejected(cache_storage->Delete(blocked_state, "c", ec));
      EXPECT_FALSE(ec.HadException());
    }
    {
      DummyExceptionStateForTesting ec;
      auto* req =
          MakeGarbageCollected<V8RequestInfo>("https://example.com/resource");
      assert_rejected(cache_storage->match(
          blocked_state, req, MultiCacheQueryOptions::Create(), ec));
      EXPECT_FALSE(ec.HadException());
    }
  };

  assert_blocked_cache_ops();
  EXPECT_EQ(fake_cache_storage.keys_count(), 0);

  // Main world succeeds and warms `CacheStorage::allowed_ = true`.
  {
    ScriptState::Scope scope(main_state);
    DummyExceptionStateForTesting ec;
    ScriptPromiseTester keys_tester(main_state,
                                    cache_storage->keys(main_state, ec));
    keys_tester.WaitUntilSettled();
    EXPECT_FALSE(ec.HadException());
    EXPECT_TRUE(keys_tester.IsFulfilled());
    EXPECT_EQ(fake_cache_storage.keys_count(), 1);
  }

  // Blocked world still rejects across all operations with 0 additional calls.
  assert_blocked_cache_ops();
  EXPECT_EQ(fake_cache_storage.keys_count(), 1);
}

TEST_F(IsolatedWorldStorageApisTest, StorageManagerAndOpfsAndBucketsBlocked) {
  ScopedResetIsolatedWorldInfo reset_blocked(kBlockedWorldId);
  WebIsolatedWorldInfo info;
  info.is_restricted = true;
  SetIsolatedWorldInfo(kBlockedWorldId, info);

  LocalFrame* frame = GetDocument().GetFrame();
  LocalDOMWindow* window = frame->DomWindow();
  FakeQuotaManagerHost fake_quota_host;
  window->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::QuotaManagerHost::Name_,
      blink::BindRepeating(&FakeQuotaManagerHost::Bind,
                           blink::Unretained(&fake_quota_host)));
  base::ScopedClosureRunner clear_binder(blink::BindOnce(
      [](LocalDOMWindow* w) {
        w->GetBrowserInterfaceBroker().SetBinderForTesting(
            mojom::blink::QuotaManagerHost::Name_, {});
      },
      WrapPersistent(window)));

  EvalIsolatedWorld(kBlockedWorldId,
                    "window._unhandled = 0;"
                    "window._outcomes = 'pending';"
                    "window.addEventListener('unhandledrejection', () => {"
                    "  window._unhandled++;"
                    "});"
                    "(async () => {"
                    "  const calls = ["
                    "    () => navigator.storage.persist(),"
                    "    () => navigator.storage.persisted(),"
                    "    () => navigator.storage.estimate(),"
                    "    () => navigator.storage.getDirectory(),"
                    "    () => navigator.storageBuckets.open('b'),"
                    "    () => navigator.storageBuckets.keys(),"
                    "    () => navigator.storageBuckets.delete('b'),"
                    "  ];"
                    "  const out = [];"
                    "  for (const fn of calls) {"
                    "    try { await fn(); out.push('ok'); }"
                    "    catch (e) { out.push(e.name + ':' + e.message); }"
                    "  }"
                    "  window._outcomes = out.join('|');"
                    "})();");
  test::RunPendingTasks();
  EXPECT_EQ(
      EvalIsolatedWorld(kBlockedWorldId,
                        "window._outcomes + '|' + String(window._unhandled)"),
      "SecurityError:Failed to execute 'persist' on 'StorageManager': "
      "Storage manager access is disabled in this isolated world.|"
      "SecurityError:Failed to execute 'persisted' on 'StorageManager': "
      "Storage manager access is disabled in this isolated world.|"
      "SecurityError:Failed to execute 'estimate' on 'StorageManager': "
      "Storage manager access is disabled in this isolated world.|"
      "SecurityError:Failed to execute 'getDirectory' on 'StorageManager': "
      "Storage directory access is disabled in this isolated world.|"
      "SecurityError:Failed to execute 'open' on 'StorageBucketManager': "
      "Storage buckets are disabled in this isolated world.|"
      "SecurityError:Failed to execute 'keys' on 'StorageBucketManager': "
      "Storage buckets are disabled in this isolated world.|"
      "SecurityError:Failed to execute 'delete' on 'StorageBucketManager': "
      "Storage buckets are disabled in this isolated world.|0");
  EXPECT_EQ(fake_quota_host.query_count(), 0);
  // `kQuotaRead` stands in for a second [MeasureAs] on `estimate()`, so it is
  // counted regardless of the isolated-world rejection.
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kQuotaRead));

  // Main-world `navigator.storage.estimate()` succeeds and hits the host.
  EvalMainWorld(
      "window._mainEstimate = 'pending';"
      "navigator.storage.estimate().then("
      "  r => { window._mainEstimate = r.usage + ':' + r.quota; },"
      "  e => { window._mainEstimate = 'err:' + e.name; });");
  test::RunPendingTasks();
  EXPECT_EQ(EvalMainWorld("window._mainEstimate"), "1234:5678");
  EXPECT_EQ(fake_quota_host.query_count(), 1);

  // Blocked world still rejects `estimate()` after main-world use with 0 extra
  // QuotaManagerHost IPCs.
  EvalIsolatedWorld(
      kBlockedWorldId,
      "window._blockedEstimateAfter = 'pending';"
      "navigator.storage.estimate().then("
      "  () => { window._blockedEstimateAfter = 'ok'; },"
      "  e => { window._blockedEstimateAfter = e.name + ':' + e.message; });");
  test::RunPendingTasks();
  EXPECT_EQ(EvalIsolatedWorld(kBlockedWorldId, "window._blockedEstimateAfter"),
            "SecurityError:Failed to execute 'estimate' on 'StorageManager': "
            "Storage manager access is disabled in this isolated world.");
  EXPECT_EQ(fake_quota_host.query_count(), 1);

  // Direct `StorageBucket::getDirectory()` from a blocked isolated world also
  // fails at the isolated-world gate.
  ScriptState* main_state = ToScriptStateForMainWorld(frame);
  ScriptState* blocked_state =
      ToScriptState(frame, *DOMWrapperWorld::EnsureIsolatedWorld(
                               main_state->GetIsolate(), kBlockedWorldId));
  mojo::PendingRemote<mojom::blink::BucketHost> bucket_remote;
  mojo::PendingReceiver<mojom::blink::BucketHost> bucket_receiver =
      bucket_remote.InitWithNewPipeAndPassReceiver();
  StorageBucket* bucket = MakeGarbageCollected<StorageBucket>(
      window->navigator(), "b", std::move(bucket_remote));
  {
    ScriptState::Scope scope(blocked_state);
    DummyExceptionStateForTesting ec;
    bucket->getDirectory(blocked_state, ec);
    EXPECT_TRUE(ec.HadException());
    EXPECT_EQ(ec.CodeAs<DOMExceptionCode>(), DOMExceptionCode::kSecurityError);
    EXPECT_EQ(ec.Message(),
              "Storage directory access is disabled in this isolated world.");
  }
}

TEST_F(IsolatedWorldStorageApisTest, LegacyFileSystemBlocked) {
  ScopedResetIsolatedWorldInfo reset_blocked(kBlockedWorldId);
  WebIsolatedWorldInfo info;
  info.is_restricted = true;
  SetIsolatedWorldInfo(kBlockedWorldId, info);

  EvalIsolatedWorld(kBlockedWorldId,
                    "window._fsResults = [];"
                    "window.webkitRequestFileSystem(window.TEMPORARY, 1024,"
                    "  () => window._fsResults.push('ok'),"
                    "  e => window._fsResults.push('req:' + e.name));"
                    "window.webkitResolveLocalFileSystemURL("
                    "  'filesystem:https://example.com/temporary/',"
                    "  () => window._fsResults.push('ok'),"
                    "  e => window._fsResults.push('res:' + e.name));");
  test::RunPendingTasks();
  EXPECT_EQ(EvalIsolatedWorld(kBlockedWorldId, "window._fsResults.join(',')"),
            "req:SecurityError,res:SecurityError");
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kRequestedFileSystemTemporary));

  // Main-world `webkitRequestFileSystem` passes the isolated-world gate and
  // records `kRequestedFileSystemTemporary`.
  EvalMainWorld(
      "window.webkitRequestFileSystem(window.TEMPORARY, 1024, () => {}, "
      "() => {});");
  test::RunPendingTasks();
  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kRequestedFileSystemTemporary));
}

TEST_F(IsolatedWorldStorageApisTest, DeprecatedStorageQuotaBlocked) {
  ScopedResetIsolatedWorldInfo reset_blocked(kBlockedWorldId);
  WebIsolatedWorldInfo info;
  info.is_restricted = true;
  SetIsolatedWorldInfo(kBlockedWorldId, info);

  LocalDOMWindow* window = GetDocument().GetFrame()->DomWindow();
  FakeQuotaManagerHost fake_quota_host;
  window->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::QuotaManagerHost::Name_,
      blink::BindRepeating(&FakeQuotaManagerHost::Bind,
                           blink::Unretained(&fake_quota_host)));
  base::ScopedClosureRunner clear_binder(blink::BindOnce(
      [](LocalDOMWindow* w) {
        w->GetBrowserInterfaceBroker().SetBinderForTesting(
            mojom::blink::QuotaManagerHost::Name_, {});
      },
      WrapPersistent(window)));

  // Blocked world accesses deprecated quota APIs BEFORE main world: both
  // methods on both attributes report SecurityError, omitted error callbacks do
  // not crash or invoke success, and no QuotaManagerHost IPCs fire. kQuotaRead
  // stands in for a second [Measure], so it is counted regardless.
  EvalIsolatedWorld(kBlockedWorldId,
                    "window._dqResults = [];"
                    "window._dqOmitted = [];"
                    "navigator.webkitTemporaryStorage.queryUsageAndQuota("
                    "  () => window._dqResults.push('tq:ok'),"
                    "  e => window._dqResults.push('tq:' + e.name));"
                    "navigator.webkitTemporaryStorage.requestQuota(1024,"
                    "  () => window._dqResults.push('tr:ok'),"
                    "  e => window._dqResults.push('tr:' + e.name));"
                    "navigator.webkitPersistentStorage.queryUsageAndQuota("
                    "  () => window._dqResults.push('pq:ok'),"
                    "  e => window._dqResults.push('pq:' + e.name));"
                    "navigator.webkitPersistentStorage.requestQuota(1024,"
                    "  () => window._dqResults.push('pr:ok'),"
                    "  e => window._dqResults.push('pr:' + e.name));"
                    "navigator.webkitTemporaryStorage.queryUsageAndQuota("
                    "  () => window._dqOmitted.push('tq:ok'));"
                    "navigator.webkitPersistentStorage.requestQuota(1024,"
                    "  () => window._dqOmitted.push('pr:ok'));"
                    "navigator.webkitTemporaryStorage.requestQuota(1024);");
  test::RunPendingTasks();
  EXPECT_EQ(EvalIsolatedWorld(kBlockedWorldId, "window._dqResults.join(',')"),
            "tq:SecurityError,tr:SecurityError,"
            "pq:SecurityError,pr:SecurityError");
  EXPECT_EQ(EvalIsolatedWorld(kBlockedWorldId, "window._dqOmitted.join(',')"),
            "");
  EXPECT_EQ(fake_quota_host.query_count(), 0);
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kQuotaRead));

  // Main world succeeds through the shared DeprecatedStorageQuota object and
  // binds its lazy QuotaManagerHost remote.
  EvalMainWorld(
      "window._mqResults = [];"
      "navigator.webkitTemporaryStorage.queryUsageAndQuota("
      "  (u, q) => window._mqResults.push(u + ':' + q),"
      "  e => window._mqResults.push('err:' + e.name));"
      "navigator.webkitPersistentStorage.requestQuota(1024,"
      "  granted => window._mqResults.push('g:' + granted),"
      "  e => window._mqResults.push('err:' + e.name));");
  test::RunPendingTasks();
  EXPECT_EQ(EvalMainWorld("window._mqResults.join(',')"), "1234:5678,g:1024");
  EXPECT_EQ(fake_quota_host.query_count(), 2);

  // Re-check blocked world AFTER main world warmed the shared object and bound
  // `quota_host_`: calls remain blocked with zero additional IPCs.
  EvalIsolatedWorld(kBlockedWorldId,
                    "window._dqAfter = [];"
                    "navigator.webkitTemporaryStorage.queryUsageAndQuota("
                    "  () => window._dqAfter.push('tq:ok'),"
                    "  e => window._dqAfter.push('tq:' + e.name));"
                    "navigator.webkitTemporaryStorage.requestQuota(1024,"
                    "  () => window._dqAfter.push('tr:ok'),"
                    "  e => window._dqAfter.push('tr:' + e.name));"
                    "navigator.webkitPersistentStorage.queryUsageAndQuota("
                    "  () => window._dqAfter.push('pq:ok'),"
                    "  e => window._dqAfter.push('pq:' + e.name));"
                    "navigator.webkitPersistentStorage.requestQuota(1024,"
                    "  () => window._dqAfter.push('pr:ok'),"
                    "  e => window._dqAfter.push('pr:' + e.name));");
  test::RunPendingTasks();
  EXPECT_EQ(EvalIsolatedWorld(kBlockedWorldId, "window._dqAfter.join(',')"),
            "tq:SecurityError,tr:SecurityError,"
            "pq:SecurityError,pr:SecurityError");
  EXPECT_EQ(fake_quota_host.query_count(), 2);
}

TEST_F(IsolatedWorldStorageApisTest,
       StorageBucketCachesAfterContextDestroyedDoesNotCrash) {
  LocalFrame* frame = GetDocument().GetFrame();
  LocalDOMWindow* window = frame->DomWindow();
  ScriptState* main_state = ToScriptStateForMainWorld(frame);

  mojo::PendingRemote<mojom::blink::BucketHost> cached_remote;
  mojo::PendingReceiver<mojom::blink::BucketHost> cached_receiver =
      cached_remote.InitWithNewPipeAndPassReceiver();
  StorageBucket* cached_bucket = MakeGarbageCollected<StorageBucket>(
      window->navigator(), "cached", std::move(cached_remote));

  mojo::PendingRemote<mojom::blink::BucketHost> uncached_remote;
  mojo::PendingReceiver<mojom::blink::BucketHost> uncached_receiver =
      uncached_remote.InitWithNewPipeAndPassReceiver();
  StorageBucket* uncached_bucket = MakeGarbageCollected<StorageBucket>(
      window->navigator(), "uncached", std::move(uncached_remote));

  // Populate `caches_` on `cached_bucket` before context destruction.
  CacheStorage* initial_caches = nullptr;
  {
    ScriptState::Scope scope(main_state);
    DummyExceptionStateForTesting ec;
    initial_caches = cached_bucket->caches(ec);
    EXPECT_NE(initial_caches, nullptr);
    EXPECT_FALSE(ec.HadException());
  }

  // Navigating to another page destroys the old window's ExecutionContext while
  // the `StorageBucket` handles remain alive.
  SimRequest next_request("https://example.com/other.html", "text/html");
  LoadURL("https://example.com/other.html");
  next_request.Complete("<!doctype html><body>other</body>");

  ASSERT_TRUE(window->IsContextDestroyed());
  ASSERT_EQ(cached_bucket->GetExecutionContext(), nullptr);
  ASSERT_EQ(uncached_bucket->GetExecutionContext(), nullptr);

  ScriptState* next_main_state =
      ToScriptStateForMainWorld(GetDocument().GetFrame());
  ScriptState::Scope scope(next_main_state);
  {
    // Already-populated `caches_` preserves `[SameObject]` after context
    // destruction.
    DummyExceptionStateForTesting ec;
    EXPECT_EQ(cached_bucket->caches(ec), initial_caches);
    EXPECT_FALSE(ec.HadException());
  }
  {
    DummyExceptionStateForTesting ec;
    EXPECT_EQ(uncached_bucket->caches(ec), nullptr);
    EXPECT_EQ(ec.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kInvalidStateError);
  }
}

}  // namespace
}  // namespace blink
