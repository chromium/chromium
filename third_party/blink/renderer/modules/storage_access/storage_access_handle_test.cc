// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/storage_access/storage_access_handle.h"

#include "base/functional/callback_helpers.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/permissions/permission.mojom-blink.h"
#include "third_party/blink/public/mojom/storage_access/storage_access_handle.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/web_isolated_world_info.h"
#include "third_party/blink/public/web/web_heap.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_exception.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_sharedworkeroptions_string.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_trustedscripturl_usvstring.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_storage_access_types.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_storage_estimate.h"
#include "third_party/blink/renderer/core/frame/csp/content_security_policy.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/modules/broadcastchannel/broadcast_channel.h"
#include "third_party/blink/renderer/modules/file_system_access/file_system_directory_handle.h"
#include "third_party/blink/renderer/modules/locks/lock_manager.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/network/http_parsers.h"
#include "third_party/blink/renderer/platform/testing/scoped_mocked_url.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"

namespace blink {

namespace {

using TestParams = std::tuple<bool,
                              bool,
                              bool,
                              bool,
                              bool,
                              bool,
                              bool,
                              bool,
                              bool,
                              bool,
                              bool,
                              bool,
                              bool>;

template <size_t N>
TestParams MakeParamsWithSetBit() {
  TestParams params;
  std::get<N>(params) = true;
  return params;
}

constexpr int32_t kBlockedWorldId = 33;

[[nodiscard]] base::ScopedClosureRunner BlockStorageInIsolatedWorld() {
  WebIsolatedWorldInfo blocked_info;
  blocked_info.is_restricted = true;
  SetIsolatedWorldInfo(kBlockedWorldId, blocked_info);
  return base::ScopedClosureRunner(blink::BindOnce([] {
    SetIsolatedWorldInfo(kBlockedWorldId, WebIsolatedWorldInfo());
    ClearIsolatedWorldRestrictionForTesting(kBlockedWorldId);
  }));
}

}  // namespace

class StorageAccessHandleTest : public testing::TestWithParam<TestParams> {
 public:
  bool all() { return std::get<0>(GetParam()); }
  bool cookies() { return std::get<1>(GetParam()); }
  bool sessionStorage() { return std::get<2>(GetParam()); }
  bool localStorage() { return std::get<3>(GetParam()); }
  bool indexedDB() { return std::get<4>(GetParam()); }
  bool locks() { return std::get<5>(GetParam()); }
  bool caches() { return std::get<6>(GetParam()); }
  bool getDirectory() { return std::get<7>(GetParam()); }
  bool estimate() { return std::get<8>(GetParam()); }
  bool createObjectURL() { return std::get<9>(GetParam()); }
  bool revokeObjectURL() { return std::get<10>(GetParam()); }
  bool BroadcastChannel() { return std::get<11>(GetParam()); }
  bool SharedWorker() { return std::get<12>(GetParam()); }

  LocalDOMWindow* getLocalDOMWindow() {
    test::ScopedMockedURLLoad scoped_mocked_url_load_root(
        KURL(kRootString), test::CoreTestDataPath("foo.html"));
    return To<LocalDOMWindow>(web_view_helper_.InitializeAndLoad(kRootString)
                                  ->GetPage()
                                  ->MainFrame()
                                  ->DomWindow());
  }

 private:
  static constexpr char kRootString[] = "http://storage/";
  test::TaskEnvironment task_environment_;
  frame_test_helpers::WebViewHelper web_view_helper_;
};

TEST_P(StorageAccessHandleTest, LoadHandle) {
  LocalDOMWindow* window = getLocalDOMWindow();
  StorageAccessTypes* storage_access_types =
      MakeGarbageCollected<StorageAccessTypes>();
  storage_access_types->setAll(all());
  storage_access_types->setCookies(cookies());
  storage_access_types->setSessionStorage(sessionStorage());
  storage_access_types->setLocalStorage(localStorage());
  storage_access_types->setIndexedDB(indexedDB());
  storage_access_types->setLocks(locks());
  storage_access_types->setCaches(caches());
  storage_access_types->setGetDirectory(getDirectory());
  storage_access_types->setEstimate(estimate());
  storage_access_types->setCreateObjectURL(createObjectURL());
  storage_access_types->setRevokeObjectURL(revokeObjectURL());
  storage_access_types->setBroadcastChannel(BroadcastChannel());
  storage_access_types->setSharedWorker(SharedWorker());
  StorageAccessHandle* storage_access_handle =
      MakeGarbageCollected<StorageAccessHandle>(
          *window, storage_access_types,
          ToScriptStateForMainWorld(window->GetFrame()));
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::kStorageAccessAPI_requestStorageAccess_BeyondCookies));
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::kStorageAccessAPI_requestStorageAccess_BeyondCookies_all),
      all());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_cookies),
      cookies());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_sessionStorage),
      sessionStorage());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_localStorage),
      localStorage());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_indexedDB),
      indexedDB());
  EXPECT_EQ(window->document()->IsUseCounted(
                WebFeature::
                    kStorageAccessAPI_requestStorageAccess_BeyondCookies_locks),
            locks());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_caches),
      caches());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_getDirectory),
      getDirectory());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_estimate),
      estimate());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_createObjectURL),
      createObjectURL());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_revokeObjectURL),
      revokeObjectURL());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_BroadcastChannel),
      BroadcastChannel());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_SharedWorker),
      SharedWorker());
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_sessionStorage_Use));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_localStorage_Use));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_indexedDB_Use));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_locks_Use));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_caches_Use));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_getDirectory_Use));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_estimate_Use));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_createObjectURL_Use));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_revokeObjectURL_Use));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_BroadcastChannel_Use));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_SharedWorker_Use));
  {
    V8TestingScope scope;
    storage_access_handle->sessionStorage(scope.GetScriptState(),
                                          scope.GetExceptionState());
    EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
              (all() || sessionStorage()) ? DOMExceptionCode::kNoError
                                          : DOMExceptionCode::kSecurityError);
    EXPECT_EQ(scope.GetExceptionState().Message(),
              (all() || sessionStorage())
                  ? nullptr
                  : StorageAccessHandle::kSessionStorageNotRequested);
  }
  {
    V8TestingScope scope;
    storage_access_handle->localStorage(scope.GetScriptState(),
                                        scope.GetExceptionState());
    EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
              (all() || localStorage()) ? DOMExceptionCode::kNoError
                                        : DOMExceptionCode::kSecurityError);
    EXPECT_EQ(scope.GetExceptionState().Message(),
              (all() || localStorage())
                  ? nullptr
                  : StorageAccessHandle::kLocalStorageNotRequested);
  }
  {
    V8TestingScope scope;
    storage_access_handle->indexedDB(scope.GetScriptState(),
                                     scope.GetExceptionState());
    EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
              (all() || indexedDB()) ? DOMExceptionCode::kNoError
                                     : DOMExceptionCode::kSecurityError);
    EXPECT_EQ(scope.GetExceptionState().Message(),
              (all() || indexedDB())
                  ? nullptr
                  : StorageAccessHandle::kIndexedDBNotRequested);
  }
  {
    V8TestingScope scope;
    storage_access_handle->locks(scope.GetExceptionState());
    EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
              (all() || locks()) ? DOMExceptionCode::kNoError
                                 : DOMExceptionCode::kSecurityError);
    EXPECT_EQ(
        scope.GetExceptionState().Message(),
        (all() || locks()) ? nullptr : StorageAccessHandle::kLocksNotRequested);
  }
  {
    V8TestingScope scope;
    storage_access_handle->caches(scope.GetScriptState(),
                                  scope.GetExceptionState());
    EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
              (all() || caches()) ? DOMExceptionCode::kNoError
                                  : DOMExceptionCode::kSecurityError);
    EXPECT_EQ(scope.GetExceptionState().Message(),
              (all() || caches()) ? nullptr
                                  : StorageAccessHandle::kCachesNotRequested);
  }
  {
    V8TestingScope scope;
    auto promise = storage_access_handle->getDirectory(
        scope.GetScriptState(), scope.GetExceptionState());
    ScriptPromiseTester tester(scope.GetScriptState(), promise);
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsRejected());
    auto* dom_exception = V8DOMException::ToWrappable(scope.GetIsolate(),
                                                      tester.Value().V8Value());
    EXPECT_EQ(dom_exception->code(),
              (uint16_t)DOMExceptionCode::kSecurityError);
    EXPECT_EQ(dom_exception->message(),
              (all() || getDirectory())
                  ? "Storage directory access is denied."
                  : StorageAccessHandle::kGetDirectoryNotRequested);
  }
  {
    V8TestingScope scope;
    auto promise = storage_access_handle->estimate(scope.GetScriptState(),
                                                   scope.GetExceptionState());
    ScriptPromiseTester tester(scope.GetScriptState(), promise);
    if (all() || estimate()) {
      EXPECT_FALSE(tester.IsFulfilled());
      EXPECT_FALSE(tester.IsRejected());
    } else {
      tester.WaitUntilSettled();
      EXPECT_TRUE(tester.IsRejected());
      auto* dom_exception = V8DOMException::ToWrappable(
          scope.GetIsolate(), tester.Value().V8Value());
      EXPECT_EQ(dom_exception->code(),
                (uint16_t)DOMExceptionCode::kSecurityError);
      EXPECT_EQ(dom_exception->message(),
                StorageAccessHandle::kEstimateNotRequested);
    }
  }
  {
    V8TestingScope scope;
    storage_access_handle->createObjectURL(
        Blob::Create(scope.GetExecutionContext()), scope.GetExceptionState());
    EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
              (all() || createObjectURL()) ? DOMExceptionCode::kNoError
                                           : DOMExceptionCode::kSecurityError);
    EXPECT_EQ(scope.GetExceptionState().Message(),
              (all() || createObjectURL())
                  ? nullptr
                  : StorageAccessHandle::kCreateObjectURLNotRequested);
  }
  {
    V8TestingScope scope;
    storage_access_handle->revokeObjectURL("", scope.GetExceptionState());
    EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
              (all() || revokeObjectURL()) ? DOMExceptionCode::kNoError
                                           : DOMExceptionCode::kSecurityError);
    EXPECT_EQ(scope.GetExceptionState().Message(),
              (all() || revokeObjectURL())
                  ? nullptr
                  : StorageAccessHandle::kRevokeObjectURLNotRequested);
  }
  {
    V8TestingScope scope;
    storage_access_handle->BroadcastChannel(scope.GetExecutionContext(), "",
                                            scope.GetExceptionState());
    EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
              (all() || BroadcastChannel()) ? DOMExceptionCode::kNoError
                                            : DOMExceptionCode::kSecurityError);
    EXPECT_EQ(scope.GetExceptionState().Message(),
              (all() || BroadcastChannel())
                  ? nullptr
                  : StorageAccessHandle::kBroadcastChannelNotRequested);
  }
  {
    V8TestingScope scope;
    storage_access_handle->SharedWorker(
        scope.GetScriptState(),
        MakeGarbageCollected<V8UnionTrustedScriptURLOrUSVString>(""), nullptr,
        scope.GetExceptionState());
    EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kSecurityError);
    EXPECT_EQ(scope.GetExceptionState().Message(),
              (all() || SharedWorker())
                  ? "Access to shared workers is denied to origin 'null'."
                  : StorageAccessHandle::kSharedWorkerNotRequested);
  }
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_sessionStorage_Use),
      all() || sessionStorage());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_localStorage_Use),
      all() || localStorage());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_indexedDB_Use),
      all() || indexedDB());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_locks_Use),
      all() || locks());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_caches_Use),
      all() || caches());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_getDirectory_Use),
      all() || getDirectory());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_estimate_Use),
      all() || estimate());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_createObjectURL_Use),
      all() || createObjectURL());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_revokeObjectURL_Use),
      all() || revokeObjectURL());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_BroadcastChannel_Use),
      all() || BroadcastChannel());
  EXPECT_EQ(
      window->document()->IsUseCounted(
          WebFeature::
              kStorageAccessAPI_requestStorageAccess_BeyondCookies_SharedWorker_Use),
      all() || SharedWorker());
}

// Test all handles.
INSTANTIATE_TEST_SUITE_P(
    /*no prefix*/,
    StorageAccessHandleTest,
    testing::ValuesIn(std::vector<TestParams>{
        // Nothing:
        TestParams(),
        // All:
        MakeParamsWithSetBit<0>(),
        // Cookies:
        MakeParamsWithSetBit<1>(),
        // Session Storage:
        MakeParamsWithSetBit<2>(),
        // Local Storage:
        MakeParamsWithSetBit<3>(),
        // IndexedDB:
        MakeParamsWithSetBit<4>(),
        // Web Locks:
        MakeParamsWithSetBit<5>(),
        // Cache Storage:
        MakeParamsWithSetBit<6>(),
        // Origin Private File System:
        MakeParamsWithSetBit<7>(),
        // Quota:
        MakeParamsWithSetBit<8>(),
        // createObjectURL:
        MakeParamsWithSetBit<9>(),
        // revokeObjectURL:
        MakeParamsWithSetBit<10>(),
        // BroadcastChannel:
        MakeParamsWithSetBit<11>(),
        // SharedWorker:
        MakeParamsWithSetBit<12>(),
    }));

TEST(StorageAccessHandleRetentionTest, Lifespan) {
  test::TaskEnvironment task_environment;
  std::unique_ptr<DummyPageHolder> holder =
      DummyPageHolder::CreateAndCommitNavigation(
          KURL("https://www.example.com"));
  LocalDOMWindow* window = holder->GetFrame().DomWindow();
  StorageAccessTypes* storage_access_types =
      MakeGarbageCollected<StorageAccessTypes>();
  storage_access_types->setBroadcastChannel(true);
  StorageAccessHandle* storage_access_handle =
      MakeGarbageCollected<StorageAccessHandle>(
          *window, storage_access_types,
          ToScriptStateForMainWorld(&holder->GetFrame()));
  V8TestingScope scope;
  class BroadcastChannel* channel = storage_access_handle->BroadcastChannel(
      scope.GetExecutionContext(), "foo", scope.GetExceptionState());
  EXPECT_TRUE(channel->IsRemoteClientConnectedForTesting());
  storage_access_handle = nullptr;
  WebHeap::CollectGarbageForTesting();
  EXPECT_TRUE(channel->IsRemoteClientConnectedForTesting());
}

TEST(StorageAccessHandleIsolatedWorldTest,
     ConstructorSkipsMetricsAndPreemptiveIpcsForStorageOnlyWhenBlocked) {
  auto reset_world = BlockStorageInIsolatedWorld();

  test::TaskEnvironment task_environment;
  std::unique_ptr<DummyPageHolder> holder =
      DummyPageHolder::CreateAndCommitNavigation(
          KURL("https://www.example.com"));
  LocalFrame* frame = &holder->GetFrame();
  LocalDOMWindow* window = frame->DomWindow();

  int bind_count = 0;
  window->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::StorageAccessHandle::Name_,
      blink::BindRepeating(
          [](int* count, mojo::ScopedMessagePipeHandle) { ++(*count); },
          blink::Unretained(&bind_count)));
  base::ScopedClosureRunner clear_binder(blink::BindOnce(
      [](LocalDOMWindow* w) {
        w->GetBrowserInterfaceBroker().SetBinderForTesting(
            mojom::blink::StorageAccessHandle::Name_, {});
      },
      WrapPersistent(window)));

  StorageAccessTypes* storage_only_types =
      MakeGarbageCollected<StorageAccessTypes>();
  storage_only_types->setSessionStorage(true);
  storage_only_types->setLocalStorage(true);
  storage_only_types->setIndexedDB(true);
  storage_only_types->setCaches(true);
  storage_only_types->setGetDirectory(true);
  storage_only_types->setEstimate(true);
  storage_only_types->setSharedWorker(true);

  ScriptState* main_state = ToScriptStateForMainWorld(frame);
  ScriptState* blocked_state =
      ToScriptState(frame, *DOMWrapperWorld::EnsureIsolatedWorld(
                               main_state->GetIsolate(), kBlockedWorldId));
  {
    ScriptState::Scope scope(blocked_state);
    MakeGarbageCollected<StorageAccessHandle>(*window, storage_only_types,
                                              blocked_state);
  }

  EXPECT_EQ(bind_count, 0);
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::kStorageAccessAPI_requestStorageAccess_BeyondCookies));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_sessionStorage));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_localStorage));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_indexedDB));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::kStorageAccessAPI_requestStorageAccess_BeyondCookies_caches));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_getDirectory));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_estimate));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_SharedWorker));

  // Main-world construction records storage counters and binds the remote.
  {
    ScriptState::Scope scope(main_state);
    MakeGarbageCollected<StorageAccessHandle>(*window, storage_only_types,
                                              main_state);
  }
  EXPECT_GT(bind_count, 0);
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_sessionStorage));
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_localStorage));
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_indexedDB));
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::kStorageAccessAPI_requestStorageAccess_BeyondCookies_caches));
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_getDirectory));
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_estimate));
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_SharedWorker));
}

TEST(StorageAccessHandleIsolatedWorldTest,
     ConstructorRecordsUngatedCountersOnlyWhenBlocked) {
  auto reset_world = BlockStorageInIsolatedWorld();

  test::TaskEnvironment task_environment;
  std::unique_ptr<DummyPageHolder> holder =
      DummyPageHolder::CreateAndCommitNavigation(
          KURL("https://www.example.com"));
  LocalFrame* frame = &holder->GetFrame();
  LocalDOMWindow* window = frame->DomWindow();

  StorageAccessTypes* types = MakeGarbageCollected<StorageAccessTypes>();
  types->setAll(true);
  types->setCookies(true);
  types->setSessionStorage(true);
  types->setLocalStorage(true);
  types->setIndexedDB(true);
  types->setLocks(true);
  types->setCaches(true);
  types->setGetDirectory(true);
  types->setEstimate(true);
  types->setCreateObjectURL(true);
  types->setRevokeObjectURL(true);
  types->setBroadcastChannel(true);
  types->setSharedWorker(true);

  ScriptState* main_state = ToScriptStateForMainWorld(frame);
  ScriptState* blocked_state =
      ToScriptState(frame, *DOMWrapperWorld::EnsureIsolatedWorld(
                               main_state->GetIsolate(), kBlockedWorldId));
  {
    ScriptState::Scope scope(blocked_state);
    MakeGarbageCollected<StorageAccessHandle>(*window, types, blocked_state);
  }

  // Ungated request-time counters are still recorded.
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::kStorageAccessAPI_requestStorageAccess_BeyondCookies));
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::kStorageAccessAPI_requestStorageAccess_BeyondCookies_all));
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_cookies));
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::kStorageAccessAPI_requestStorageAccess_BeyondCookies_locks));
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_createObjectURL));
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_revokeObjectURL));
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_BroadcastChannel));

  // Storage-gated request-time counters are skipped.
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_sessionStorage));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_localStorage));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_indexedDB));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::kStorageAccessAPI_requestStorageAccess_BeyondCookies_caches));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_getDirectory));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_estimate));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_SharedWorker));
}

TEST(StorageAccessHandleIsolatedWorldTest,
     BlocksStorageApisAndSkipsUseCounters) {
  auto reset_world = BlockStorageInIsolatedWorld();

  test::TaskEnvironment task_environment;
  std::unique_ptr<DummyPageHolder> holder =
      DummyPageHolder::CreateAndCommitNavigation(
          KURL("https://www.example.com"));
  LocalFrame* frame = &holder->GetFrame();
  LocalDOMWindow* window = frame->DomWindow();
  StorageAccessTypes* types = MakeGarbageCollected<StorageAccessTypes>();
  types->setAll(true);
  ScriptState* main_state = ToScriptStateForMainWorld(frame);
  StorageAccessHandle* handle =
      MakeGarbageCollected<StorageAccessHandle>(*window, types, main_state);

  ScriptState* blocked_state =
      ToScriptState(frame, *DOMWrapperWorld::EnsureIsolatedWorld(
                               main_state->GetIsolate(), kBlockedWorldId));
  {
    ScriptState::Scope scope(blocked_state);

    DummyExceptionStateForTesting session_ec;
    EXPECT_EQ(handle->sessionStorage(blocked_state, session_ec), nullptr);
    EXPECT_EQ(session_ec.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kSecurityError);
    EXPECT_EQ(session_ec.Message(),
              StorageAccessHandle::kStorageDisabledInIsolatedWorld);

    DummyExceptionStateForTesting local_ec;
    EXPECT_EQ(handle->localStorage(blocked_state, local_ec), nullptr);
    EXPECT_EQ(local_ec.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kSecurityError);
    EXPECT_EQ(local_ec.Message(),
              StorageAccessHandle::kStorageDisabledInIsolatedWorld);

    DummyExceptionStateForTesting idb_ec;
    EXPECT_EQ(handle->indexedDB(blocked_state, idb_ec), nullptr);
    EXPECT_EQ(idb_ec.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kSecurityError);
    EXPECT_EQ(idb_ec.Message(),
              StorageAccessHandle::kStorageDisabledInIsolatedWorld);

    DummyExceptionStateForTesting caches_ec;
    EXPECT_EQ(handle->caches(blocked_state, caches_ec), nullptr);
    EXPECT_EQ(caches_ec.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kSecurityError);
    EXPECT_EQ(caches_ec.Message(),
              StorageAccessHandle::kStorageDisabledInIsolatedWorld);

    DummyExceptionStateForTesting estimate_ec;
    auto estimate_promise = handle->estimate(blocked_state, estimate_ec);
    EXPECT_FALSE(estimate_ec.HadException());
    ScriptPromiseTester estimate_tester(blocked_state, estimate_promise);
    estimate_tester.WaitUntilSettled();
    EXPECT_TRUE(estimate_tester.IsRejected());
    auto* estimate_err = V8DOMException::ToWrappable(
        blocked_state->GetIsolate(), estimate_tester.Value().V8Value());
    ASSERT_NE(estimate_err, nullptr);
    EXPECT_EQ(estimate_err->code(),
              static_cast<uint16_t>(DOMExceptionCode::kSecurityError));
    EXPECT_EQ(estimate_err->message(),
              StorageAccessHandle::kStorageDisabledInIsolatedWorld);

    DummyExceptionStateForTesting dir_ec;
    auto dir_promise = handle->getDirectory(blocked_state, dir_ec);
    EXPECT_FALSE(dir_ec.HadException());
    ScriptPromiseTester dir_tester(blocked_state, dir_promise);
    dir_tester.WaitUntilSettled();
    EXPECT_TRUE(dir_tester.IsRejected());
    auto* dir_err = V8DOMException::ToWrappable(blocked_state->GetIsolate(),
                                                dir_tester.Value().V8Value());
    ASSERT_NE(dir_err, nullptr);
    EXPECT_EQ(dir_err->code(),
              static_cast<uint16_t>(DOMExceptionCode::kSecurityError));
    EXPECT_EQ(dir_err->message(),
              StorageAccessHandle::kStorageDisabledInIsolatedWorld);

    DummyExceptionStateForTesting sw_ec;
    auto* sw_url = MakeGarbageCollected<V8UnionTrustedScriptURLOrUSVString>(
        "https://www.example.com/shared.js");
    EXPECT_EQ(handle->SharedWorker(blocked_state, sw_url, nullptr, sw_ec),
              nullptr);
    EXPECT_EQ(sw_ec.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kSecurityError);
    EXPECT_EQ(sw_ec.Message(),
              StorageAccessHandle::kStorageDisabledInIsolatedWorld);
  }

  // Ungated accessors (e.g., `locks()`) remain usable on a handle constructed
  // in the blocked isolated world.
  {
    ScriptState::Scope scope(blocked_state);
    StorageAccessHandle* blocked_handle =
        MakeGarbageCollected<StorageAccessHandle>(*window, types,
                                                  blocked_state);
    DummyExceptionStateForTesting locks_ec;
    EXPECT_NE(blocked_handle->locks(locks_ec), nullptr);
    EXPECT_FALSE(locks_ec.HadException());
  }
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_locks_Use));

  // Blocked calls must not increment any of the BeyondCookies *_Use counters.
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_sessionStorage_Use));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_localStorage_Use));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_indexedDB_Use));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_caches_Use));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_getDirectory_Use));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_estimate_Use));
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_SharedWorker_Use));

  // Main world retains access and records the *_Use counters.
  {
    ScriptState::Scope scope(main_state);

    DummyExceptionStateForTesting session_ec;
    handle->sessionStorage(main_state, session_ec);
    EXPECT_FALSE(session_ec.HadException());

    DummyExceptionStateForTesting local_ec;
    handle->localStorage(main_state, local_ec);
    EXPECT_FALSE(local_ec.HadException());

    DummyExceptionStateForTesting idb_ec;
    EXPECT_NE(handle->indexedDB(main_state, idb_ec), nullptr);
    EXPECT_FALSE(idb_ec.HadException());

    DummyExceptionStateForTesting caches_ec;
    EXPECT_NE(handle->caches(main_state, caches_ec), nullptr);
    EXPECT_FALSE(caches_ec.HadException());

    DummyExceptionStateForTesting estimate_ec;
    handle->estimate(main_state, estimate_ec);
    EXPECT_FALSE(estimate_ec.HadException());

    DummyExceptionStateForTesting dir_ec;
    handle->getDirectory(main_state, dir_ec);
    EXPECT_FALSE(dir_ec.HadException());

    DummyExceptionStateForTesting sw_ec;
    auto* sw_url = MakeGarbageCollected<V8UnionTrustedScriptURLOrUSVString>(
        "https://www.example.com/shared.js");
    auto* sw_options = MakeGarbageCollected<V8UnionSharedWorkerOptionsOrString>(
        g_empty_string);
    handle->SharedWorker(main_state, sw_url, sw_options, sw_ec);
    EXPECT_FALSE(sw_ec.HadException());
  }

  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_sessionStorage_Use));
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_localStorage_Use));
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_indexedDB_Use));
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_caches_Use));
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_getDirectory_Use));
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_estimate_Use));
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_SharedWorker_Use));

  // Even when the page enforces Trusted Types, blocked-world `SharedWorker()`
  // fails on the isolated-world check before invoking Trusted Types.
  window->GetContentSecurityPolicy()->AddPolicies(ParseContentSecurityPolicies(
      "require-trusted-types-for 'script'",
      network::mojom::ContentSecurityPolicyType::kEnforce,
      network::mojom::ContentSecurityPolicySource::kMeta,
      *(window->GetSecurityOrigin())));
  {
    ScriptState::Scope scope(blocked_state);
    DummyExceptionStateForTesting tt_sw_ec;
    auto* sw_url = MakeGarbageCollected<V8UnionTrustedScriptURLOrUSVString>(
        "https://www.example.com/shared.js");
    EXPECT_EQ(handle->SharedWorker(blocked_state, sw_url, nullptr, tt_sw_ec),
              nullptr);
    EXPECT_EQ(tt_sw_ec.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kSecurityError);
    EXPECT_EQ(tt_sw_ec.Message(),
              StorageAccessHandle::kStorageDisabledInIsolatedWorld);
  }
  EXPECT_FALSE(window->document()->IsUseCounted(
      WebFeature::kTrustedTypesAssignmentError));

  // Verify Trusted Types is enforced for the main world.
  {
    ScriptState::Scope scope(main_state);
    DummyExceptionStateForTesting main_tt_ec;
    auto* sw_url = MakeGarbageCollected<V8UnionTrustedScriptURLOrUSVString>(
        "https://www.example.com/shared.js");
    auto* sw_options = MakeGarbageCollected<V8UnionSharedWorkerOptionsOrString>(
        g_empty_string);
    EXPECT_EQ(handle->SharedWorker(main_state, sw_url, sw_options, main_tt_ec),
              nullptr);
    EXPECT_TRUE(main_tt_ec.HadException());
    EXPECT_NE(main_tt_ec.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kSecurityError);
  }
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::kTrustedTypesAssignmentError));
}

class StorageAccessHandleIsolatedWorldSimTest : public SimTest {
 protected:
  String EvalIsolatedWorld(WebLocalFrame* web_frame,
                           int32_t world_id,
                           const char* script) {
    v8::Isolate* isolate =
        ToScriptStateForMainWorld(GetDocument().GetFrame())->GetIsolate();
    v8::HandleScope scope(isolate);
    v8::Local<v8::Value> val =
        web_frame->ExecuteScriptInIsolatedWorldAndReturnValue(
            world_id, WebScriptSource(WebString::FromUtf8(script)),
            BackForwardCacheAware::kAllow);
    if (val.IsEmpty() || !val->IsString()) {
      return String();
    }
    return ToCoreString(isolate, val.As<v8::String>());
  }
};

TEST_F(StorageAccessHandleIsolatedWorldSimTest,
       RequestStorageAccessRejectsStorageOnlyRequestsUpfront) {
  auto reset_world = BlockStorageInIsolatedWorld();

  SimRequest main_request("https://example.com/main.html", "text/html");
  SimRequest sub_request("https://sub.example.com/sub.html", "text/html");
  LoadURL("https://example.com/main.html");
  main_request.Complete(
      "<!doctype html><body>"
      "<iframe src='https://sub.example.com/sub.html'></iframe>"
      "</body>");
  sub_request.Complete("<!doctype html><body>sub</body>");

  GetDocument().GetFrame()->GetSettings()->SetScriptEnabled(true);
  auto* child_frame =
      DynamicTo<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  ASSERT_NE(child_frame, nullptr);
  LocalDOMWindow* child_window = child_frame->DomWindow();
  WebLocalFrame* child_web_frame = MainFrame().FirstChild()->ToWebLocalFrame();
  ASSERT_NE(child_web_frame, nullptr);

  int permission_bind_count = 0;
  child_window->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::PermissionService::Name_,
      blink::BindRepeating(
          [](int* count, mojo::ScopedMessagePipeHandle) { ++(*count); },
          blink::Unretained(&permission_bind_count)));
  base::ScopedClosureRunner clear_binder(blink::BindOnce(
      [](LocalDOMWindow* w) {
        w->GetBrowserInterfaceBroker().SetBinderForTesting(
            mojom::blink::PermissionService::Name_, {});
      },
      WrapPersistent(child_window)));

  EvalIsolatedWorld(
      child_web_frame, kBlockedWorldId,
      "window._saOutcomes = 'pending';"
      "(async () => {"
      "  const opts = ["
      "    {sessionStorage: true},"
      "    {localStorage: true},"
      "    {indexedDB: true},"
      "    {caches: true},"
      "    {getDirectory: true},"
      "    {estimate: true},"
      "    {SharedWorker: true},"
      "  ];"
      "  const out = [];"
      "  for (const opt of opts) {"
      "    try { await document.requestStorageAccess(opt); out.push('ok'); }"
      "    catch (e) { out.push(e.name + ':' + e.message); }"
      "  }"
      "  window._saOutcomes = out.join('|');"
      "})();");
  test::RunPendingTasks();

  const String expected_item = StrCat(
      {"SecurityError:", StorageAccessHandle::kStorageDisabledInIsolatedWorld});
  EXPECT_EQ(
      EvalIsolatedWorld(child_web_frame, kBlockedWorldId, "window._saOutcomes"),
      StrCat({expected_item, "|", expected_item, "|", expected_item, "|",
              expected_item, "|", expected_item, "|", expected_item, "|",
              expected_item}));
  EXPECT_EQ(permission_bind_count, 0);

  // Requesting an ungated capability (locks) still reaches PermissionService.
  EvalIsolatedWorld(
      child_web_frame, kBlockedWorldId,
      "document.requestStorageAccess({locks: true}).catch(() => {});");
  test::RunPendingTasks();
  EXPECT_GT(permission_bind_count, 0);
}

TEST_F(StorageAccessHandleIsolatedWorldSimTest,
       GetDirectoryAndEstimateWithDetachedContextThrowWithoutDcheck) {
  auto reset_world = BlockStorageInIsolatedWorld();

  SimRequest main_request("https://example.com/main.html", "text/html");
  LoadURL("https://example.com/main.html");
  main_request.Complete("<!doctype html><body>main</body>");
  GetDocument().GetFrame()->GetSettings()->SetScriptEnabled(true);

  LocalFrame* frame = GetDocument().GetFrame();
  LocalDOMWindow* window = frame->DomWindow();
  ScriptState* main_state = ToScriptStateForMainWorld(frame);
  ScriptState* blocked_state =
      ToScriptState(frame, *DOMWrapperWorld::EnsureIsolatedWorld(
                               main_state->GetIsolate(), kBlockedWorldId));

  StorageAccessTypes* types = MakeGarbageCollected<StorageAccessTypes>();
  types->setAll(true);
  StorageAccessHandle* handle =
      MakeGarbageCollected<StorageAccessHandle>(*window, types, main_state);

  // Navigate away so `blocked_state`'s context becomes invalid.
  SimRequest next_request("https://example.com/other.html", "text/html");
  LoadURL("https://example.com/other.html");
  next_request.Complete("<!doctype html><body>other</body>");
  ASSERT_FALSE(blocked_state->ContextIsValid());

  ScriptState* next_main_state =
      ToScriptStateForMainWorld(GetDocument().GetFrame());
  ScriptState::Scope scope(next_main_state);
  {
    DummyExceptionStateForTesting dir_ec;
    handle->getDirectory(blocked_state, dir_ec);
    EXPECT_TRUE(dir_ec.HadException());
    EXPECT_EQ(dir_ec.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kSecurityError);
    EXPECT_EQ(dir_ec.Message(),
              StorageAccessHandle::kStorageDisabledInIsolatedWorld);
  }
  {
    DummyExceptionStateForTesting est_ec;
    handle->estimate(blocked_state, est_ec);
    EXPECT_TRUE(est_ec.HadException());
    EXPECT_EQ(est_ec.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kSecurityError);
    EXPECT_EQ(est_ec.Message(),
              StorageAccessHandle::kStorageDisabledInIsolatedWorld);
  }
}

}  // namespace blink
