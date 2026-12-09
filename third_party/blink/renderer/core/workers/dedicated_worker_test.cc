// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/workers/dedicated_worker_test.h"

#include <bitset>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "net/http/http_response_headers.h"
#include "net/storage_access_api/status.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy.h"
#include "services/network/public/mojom/content_security_policy.mojom-blink.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-blink.h"
#include "services/network/public/mojom/referrer_policy.mojom-blink.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom-blink.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/permissions_policy/document_policy.h"
#include "third_party/blink/public/common/user_agent/user_agent_metadata.h"
#include "third_party/blink/public/mojom/script/script_type.mojom-blink.h"
#include "third_party/blink/public/mojom/security_context/insecure_request_policy.mojom-blink.h"
#include "third_party/blink/public/mojom/v8_cache_options.mojom-blink.h"
#include "third_party/blink/public/mojom/worker/dedicated_worker_host.mojom-blink.h"
#include "third_party/blink/public/platform/scheduler/web_scoped_virtual_time_pauser.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/public/platform/web_isolated_world_info.h"
#include "third_party/blink/public/platform/web_worker_fetch_context.h"
#include "third_party/blink/renderer/bindings/core/v8/sanitize_script_errors.h"
#include "third_party/blink/renderer/bindings/core/v8/serialization/post_message_helper.h"
#include "third_party/blink/renderer/bindings/core/v8/serialization/serialized_script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/serialization/unpacked_serialized_script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_message_port.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_post_message_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_trustedscripturl_usvstring.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_worker_options.h"
#include "third_party/blink/renderer/bindings/core/v8/worker_or_worklet_script_controller.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/event_interface_names.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/events/error_event.h"
#include "third_party/blink/renderer/core/events/message_event.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/inspector/console_message_storage.h"
#include "third_party/blink/renderer/core/inspector/thread_debugger_common_impl.h"
#include "third_party/blink/renderer/core/inspector/worker_thread_debugger.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/loader/worker_fetch_context.h"
#include "third_party/blink/renderer/core/loader/worker_resource_timing_notifier_impl.h"
#include "third_party/blink/renderer/core/messaging/blink_transferable_message.h"
#include "third_party/blink/renderer/core/messaging/message_channel.h"
#include "third_party/blink/renderer/core/messaging/message_port.h"
#include "third_party/blink/renderer/core/offscreencanvas/offscreen_canvas.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/core/script/script.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/testing/wait_for_event.h"
#include "third_party/blink/renderer/core/workers/custom_event_message.h"
#include "third_party/blink/renderer/core/workers/dedicated_worker.h"
#include "third_party/blink/renderer/core/workers/dedicated_worker_global_scope.h"
#include "third_party/blink/renderer/core/workers/dedicated_worker_messaging_proxy.h"
#include "third_party/blink/renderer/core/workers/dedicated_worker_object_proxy.h"
#include "third_party/blink/renderer/core/workers/dedicated_worker_thread.h"
#include "third_party/blink/renderer/core/workers/global_scope_creation_params.h"
#include "third_party/blink/renderer/core/workers/parent_execution_context_task_runners.h"
#include "third_party/blink/renderer/core/workers/worker_backing_thread_startup_data.h"
#include "third_party/blink/renderer/core/workers/worker_clients.h"
#include "third_party/blink/renderer/core/workers/worker_global_scope.h"
#include "third_party/blink/renderer/core/workers/worker_or_worklet_global_scope.h"
#include "third_party/blink/renderer/core/workers/worker_settings.h"
#include "third_party/blink/renderer/core/workers/worker_thread.h"
#include "third_party/blink/renderer/core/workers/worker_thread_test_helper.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/source_location.h"
#include "third_party/blink/renderer/platform/graphics/begin_frame_provider_params.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_client_settings_object_snapshot.h"
#include "third_party/blink/renderer/platform/loader/fetch/https_state.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_loader_options.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_request.h"
#include "third_party/blink/renderer/platform/loader/testing/test_resource_fetcher_properties.h"
#include "third_party/blink/renderer/platform/network/http_names.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/scheduler/public/worker_scheduler.h"
#include "third_party/blink/renderer/platform/supplementable.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/weborigin/security_policy.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "v8-value.h"

namespace blink {

namespace {

constexpr char kCustomEventName[] = "custom";
constexpr char kCustomErrorEventName[] = "customerror";

class CustomEventWithData final : public Event {
 public:
  explicit CustomEventWithData(const AtomicString& event_type)
      : Event(event_type, Bubbles::kNo, Cancelable::kNo) {}
  explicit CustomEventWithData(const AtomicString& event_type,
                               scoped_refptr<SerializedScriptValue> data)
      : CustomEventWithData(event_type, std::move(data), nullptr) {}

  explicit CustomEventWithData(const AtomicString& event_type,
                               scoped_refptr<SerializedScriptValue> data,
                               GCedMessagePortArray* ports)
      : Event(event_type, Bubbles::kNo, Cancelable::kNo),
        data_as_serialized_script_value_(
            SerializedScriptValue::Unpack(std::move(data))),
        ports_(ports) {}

  void Trace(Visitor* visitor) const override {
    visitor->Trace(data_as_serialized_script_value_);
    visitor->Trace(ports_);
    Event::Trace(visitor);
  }
  SerializedScriptValue* DataAsSerializedScriptValue() const {
    if (!data_as_serialized_script_value_) {
      return nullptr;
    }
    return data_as_serialized_script_value_->Value();
  }

  GCedMessagePortArray* ports() { return ports_; }

 private:
  Member<UnpackedSerializedScriptValue> data_as_serialized_script_value_;
  Member<GCedMessagePortArray> ports_;
};

ScriptValue CreateStringScriptValue(ScriptState* script_state,
                                    const String& str) {
  return ScriptValue(script_state->GetIsolate(),
                     V8String(script_state->GetIsolate(), str));
}

CrossThreadFunction<Event*(ScriptState*, CustomEventMessage)>
CustomEventFactoryCallback(base::RepeatingClosure quit_closure,
                           CustomEventWithData** out_event = nullptr) {
  return CrossThreadBindRepeating(base::BindLambdaForTesting(
      [quit_closure = std::move(quit_closure), out_event](
          ScriptState*, CustomEventMessage data) -> Event* {
        CustomEventWithData* result = MakeGarbageCollected<CustomEventWithData>(
            AtomicString::FromUtf8(kCustomEventName), std::move(data.message));
        if (out_event) {
          *out_event = result;
        }
        quit_closure.Run();
        return result;
      }));
}

CrossThreadFunction<Event*(ScriptState*)> CustomEventFactoryErrorCallback(
    base::RepeatingClosure quit_closure,
    Event** out_event = nullptr) {
  return CrossThreadBindRepeating(base::BindLambdaForTesting(
      [quit_closure = std::move(quit_closure), out_event](ScriptState*) {
        Event* result = MakeGarbageCollected<CustomEventWithData>(
            AtomicString::FromUtf8(kCustomErrorEventName));
        if (out_event) {
          *out_event = result;
        }
        quit_closure.Run();
        return result;
      }));
}

CrossThreadFunction<Event*(ScriptState*, CustomEventMessage)>
CustomEventWithPortsFactoryCallback(base::RepeatingClosure quit_closure,
                                    CustomEventWithData** out_event = nullptr) {
  return CrossThreadBindRepeating(base::BindLambdaForTesting(
      [quit_closure = std::move(quit_closure), out_event](
          ScriptState* script_state, CustomEventMessage message) -> Event* {
        GCedMessagePortArray* ports = MessagePort::EntanglePorts(
            *ExecutionContext::From(script_state), std::move(message.ports));
        CustomEventWithData* result = MakeGarbageCollected<CustomEventWithData>(
            AtomicString::FromUtf8(kCustomEventName),
            std::move(message.message), ports);
        if (out_event) {
          *out_event = result;
        }
        quit_closure.Run();
        return result;
      }));
}

}  // namespace

class DedicatedWorkerThreadForTest final : public DedicatedWorkerThread {
 public:
  DedicatedWorkerThreadForTest(ExecutionContext* parent_execution_context,
                               DedicatedWorkerObjectProxy& worker_object_proxy)
      : DedicatedWorkerThread(
            parent_execution_context,
            worker_object_proxy,
            mojo::PendingRemote<mojom::blink::DedicatedWorkerHost>(),
            mojo::PendingRemote<
                mojom::blink::BackForwardCacheControllerHost>()) {
    worker_backing_thread_ = std::make_unique<WorkerBackingThread>(
        ThreadCreationParams(ThreadType::kTestThread));
  }

  WorkerOrWorkletGlobalScope* CreateWorkerGlobalScope(
      std::unique_ptr<GlobalScopeCreationParams> creation_params) override {
    // Needed to avoid calling into an uninitialized broker.
    if (!creation_params->browser_interface_broker) {
      (void)creation_params->browser_interface_broker
          .InitWithNewPipeAndPassReceiver();
    }
    auto* global_scope = DedicatedWorkerGlobalScope::Create(
        std::move(creation_params), this, time_origin_,
        mojo::PendingRemote<mojom::blink::DedicatedWorkerHost>(),
        mojo::PendingRemote<mojom::blink::BackForwardCacheControllerHost>());
    // Initializing a global scope with a dummy creation params may emit warning
    // messages (e.g., invalid CSP directives).
    return global_scope;
  }

  // Emulates API use on DedicatedWorkerGlobalScope.
  void CountFeature(WebFeature feature, CrossThreadOnceClosure quit_closure) {
    EXPECT_TRUE(IsCurrentThread());
    GlobalScope()->CountUse(feature);
    PostCrossThreadTask(*GetParentTaskRunnerForTesting(), FROM_HERE,
                        CrossThreadBindOnce(std::move(quit_closure)));
  }
  void CountWebDXFeature(WebDXFeature feature,
                         CrossThreadOnceClosure quit_closure) {
    EXPECT_TRUE(IsCurrentThread());
    GlobalScope()->CountWebDXFeature(feature);
    PostCrossThreadTask(*GetParentTaskRunnerForTesting(), FROM_HERE,
                        CrossThreadBindOnce(std::move(quit_closure)));
  }

  // Emulates deprecated API use on DedicatedWorkerGlobalScope.
  void CountDeprecation(WebFeature feature,
                        CrossThreadOnceClosure quit_closure) {
    EXPECT_TRUE(IsCurrentThread());
    Deprecation::CountDeprecation(GlobalScope(), feature);
    PostCrossThreadTask(*GetParentTaskRunnerForTesting(), FROM_HERE,
                        CrossThreadBindOnce(std::move(quit_closure)));
  }

  void TestTaskRunner(CrossThreadOnceClosure quit_closure) {
    EXPECT_TRUE(IsCurrentThread());
    scoped_refptr<base::SingleThreadTaskRunner> task_runner =
        GlobalScope()->GetTaskRunner(TaskType::kInternalTest);
    EXPECT_TRUE(task_runner->RunsTasksInCurrentSequence());
    PostCrossThreadTask(*GetParentTaskRunnerForTesting(), FROM_HERE,
                        CrossThreadBindOnce(std::move(quit_closure)));
  }
};

class DedicatedWorkerObjectProxyForTest final
    : public DedicatedWorkerObjectProxy {
 public:
  DedicatedWorkerObjectProxyForTest(
      DedicatedWorkerMessagingProxy* messaging_proxy,
      ParentExecutionContextTaskRunners* parent_execution_context_task_runners)
      : DedicatedWorkerObjectProxy(messaging_proxy,
                                   parent_execution_context_task_runners,
                                   DedicatedWorkerToken()) {}

  void CountFeature(WebFeature feature) override {
    // Any feature should be reported only one time.
    EXPECT_FALSE(reported_features_[static_cast<size_t>(feature)]);
    reported_features_.set(static_cast<size_t>(feature));
    DedicatedWorkerObjectProxy::CountFeature(feature);
  }

  void CountWebDXFeature(WebDXFeature feature) override {
    // Any feature should be reported only one time.
    EXPECT_FALSE(reported_webdx_features_[static_cast<size_t>(feature)]);
    reported_webdx_features_.set(static_cast<size_t>(feature));
    DedicatedWorkerObjectProxy::CountWebDXFeature(feature);
  }

  void WaitUntilDidEvaluateTopLevelScript() {
    did_evaluate_top_level_script_.Run();
  }

  void DidEvaluateTopLevelScript(
      bool success,
      const JavaScriptFrameworkDetectionResult& result) override {
    did_evaluate_top_level_script_.Quit();
    DedicatedWorkerObjectProxy::DidEvaluateTopLevelScript(success, result);
  }

  void SetDidTerminateWorkerThreadEvent(base::WaitableEvent* event) {
    did_terminate_worker_thread_event_ = event;
  }

  void DidTerminateWorkerThread() override {
    // Copy `event` first: once the base class has posted
    // `WorkerThreadTerminated()`, `this` may be destroyed at any time.
    base::WaitableEvent* event = did_terminate_worker_thread_event_;
    DedicatedWorkerObjectProxy::DidTerminateWorkerThread();
    if (event) {
      event->Signal();
    }
  }

 private:
  std::bitset<static_cast<size_t>(WebFeature::kMaxValue) + 1>
      reported_features_;
  std::bitset<static_cast<size_t>(WebDXFeature::kMaxValue) + 1>
      reported_webdx_features_;
  // Allow nestable tasks so `WaitUntilDidEvaluateTopLevelScript()` also works
  // when starting a nested worker inside a task on a parent `WorkerThread`.
  base::RunLoop did_evaluate_top_level_script_{
      base::RunLoop::Type::kNestableTasksAllowed};
  raw_ptr<base::WaitableEvent> did_terminate_worker_thread_event_ = nullptr;
};

class DedicatedWorkerMessagingProxyForTest
    : public DedicatedWorkerMessagingProxy {
 public:
  DedicatedWorkerMessagingProxyForTest(ExecutionContext* execution_context,
                                       DedicatedWorker* worker_object)
      : DedicatedWorkerMessagingProxy(
            execution_context,
            worker_object,
            [](DedicatedWorkerMessagingProxy* messaging_proxy,
               DedicatedWorker*,
               ParentExecutionContextTaskRunners* runners) {
              return std::make_unique<DedicatedWorkerObjectProxyForTest>(
                  messaging_proxy, runners);
            }) {
    script_url_ = KURL("http://fake.url/");
  }

  ~DedicatedWorkerMessagingProxyForTest() override = default;

  // Clears `worker_object_` to simulate the parent Worker object having been
  // garbage-collected before an error event is dispatched on the parent thread.
  void ClearWorkerObjectForTesting() { worker_object_ = nullptr; }

  // Overrides the URL used to initialize the worker global scope. Use a local
  // scheme (e.g. blob:) to exercise the policy-container inheritance branch in
  // DedicatedWorkerGlobalScope::Initialize().
  void SetScriptURLForTesting(const KURL& script_url) {
    script_url_ = script_url;
  }

  // Builds the default GlobalScopeCreationParams used by StartWorker(), based
  // on the current `script_url_`.
  std::unique_ptr<GlobalScopeCreationParams>
  CreateGlobalScopeCreationParamsForTest() {
    scoped_refptr<const SecurityOrigin> security_origin =
        SecurityOrigin::Create(script_url_);
    std::unique_ptr<WorkerSettings> worker_settings =
        GetExecutionContext()->IsWindow()
            ? std::make_unique<WorkerSettings>(
                  To<LocalDOMWindow>(GetExecutionContext())
                      ->GetFrame()
                      ->GetSettings())
            : WorkerSettings::Copy(To<WorkerGlobalScope>(GetExecutionContext())
                                       ->GetWorkerSettings());
    return GlobalScopeCreationParams::CreateForWorkerForTesting(
        security_origin.get(), script_url_,
        GetExecutionContext()->GetExecutionContextToken(),
        std::move(worker_settings));
  }

  // Starts a worker at `script_url` (which may be a local scheme such as blob:)
  // whose creation params carry `creator_policy` as the creator's document
  // policy, so the local-scheme inheritance path can be exercised.
  void StartWorkerWithCreatorDocumentPolicy(
      const KURL& script_url,
      DocumentPolicy::ParsedDocumentPolicy creator_policy) {
    SetScriptURLForTesting(script_url);
    auto params = CreateGlobalScopeCreationParamsForTest();
    params->creator_document_policy.policy = std::move(creator_policy);
    StartWorker(/*source_code=*/"", std::move(params));
  }

  void StartWorkerWithoutEvaluatingScript(
      std::unique_ptr<GlobalScopeCreationParams> params = nullptr) {
    if (!params) {
      params = CreateGlobalScopeCreationParamsForTest();
    }
    InitializeWorkerThread(
        std::move(params),
        WorkerBackingThreadStartupData(
            WorkerBackingThreadStartupData::HeapLimitMode::kDefault,
            WorkerBackingThreadStartupData::AtomicsWaitMode::kAllow),
        base::UnguessableToken::Create());
  }

  void StartWorker(
      const String& source_code,
      std::unique_ptr<GlobalScopeCreationParams> params = nullptr) {
    StartWorkerWithoutEvaluatingScript(std::move(params));

    // `DedicatedWorkerGlobalScope::Initialize()` is called upon worker
    // top-level script evaluation.
    RunWorkerToplevelScriptForTesting(*GetWorkerThread(),
                                      SecurityOrigin::Create(script_url_).get(),
                                      source_code, script_url_);
  }

  DedicatedWorkerThreadForTest* GetDedicatedWorkerThread() {
    return static_cast<DedicatedWorkerThreadForTest*>(GetWorkerThread());
  }

  DedicatedWorkerObjectProxyForTest& GetDedicatedWorkerObjectProxy() {
    return static_cast<DedicatedWorkerObjectProxyForTest&>(WorkerObjectProxy());
  }

  void SetWorkerThreadTerminatedEvent(base::WaitableEvent* event) {
    worker_thread_terminated_event_ = event;
  }

  void WorkerThreadTerminated() override {
    // Copy `event` first: the base class may destroy `this`.
    base::WaitableEvent* event = worker_thread_terminated_event_;
    DedicatedWorkerMessagingProxy::WorkerThreadTerminated();
    if (event) {
      event->Signal();
    }
  }

  void Trace(Visitor* visitor) const override {
    DedicatedWorkerMessagingProxy::Trace(visitor);
  }

  const KURL& script_url() const { return script_url_; }

 private:
  std::unique_ptr<WorkerThread> CreateWorkerThread() override {
    return std::make_unique<DedicatedWorkerThreadForTest>(GetExecutionContext(),
                                                          WorkerObjectProxy());
  }

  KURL script_url_;
  raw_ptr<base::WaitableEvent> worker_thread_terminated_event_ = nullptr;
};

class FakeWebDedicatedWorkerHostFactoryClient
    : public WebDedicatedWorkerHostFactoryClient {
 public:
  using CreateWorkerHostCallback =
      base::RepeatingCallback<void(const network::ParsedPermissionsPolicy&)>;

  explicit FakeWebDedicatedWorkerHostFactoryClient(
      CreateWorkerHostCallback on_create_worker_host = {})
      : on_create_worker_host_(std::move(on_create_worker_host)) {}

  // Implements WebDedicatedWorkerHostFactoryClient.
  void CreateWorkerHost(
      const DedicatedWorkerToken& dedicated_worker_token,
      const WebURL& script_url,
      network::mojom::CredentialsMode credentials_mode,
      const WebFetchClientSettingsObject& fetch_client_settings_object,
      CrossVariantMojoRemote<blink::mojom::BlobURLTokenInterfaceBase>
          blob_url_token,
      const network::ParsedPermissionsPolicy& allow_parameter) override {
    if (on_create_worker_host_) {
      on_create_worker_host_.Run(allow_parameter);
    }
  }
  scoped_refptr<blink::WebWorkerFetchContext> CloneWorkerFetchContext(
      WebWorkerFetchContext* web_worker_fetch_context,
      scoped_refptr<base::SingleThreadTaskRunner> task_runner) override {
    return nullptr;
  }

 private:
  CreateWorkerHostCallback on_create_worker_host_;
};

class FakeWebDedicatedWorkerHostFactoryClientPlatformSupport
    : public TestingPlatformSupport {
 public:
  std::unique_ptr<blink::WebDedicatedWorkerHostFactoryClient>
  CreateDedicatedWorkerHostFactoryClient(
      WebDedicatedWorker* worker,
      const BrowserInterfaceBrokerProxy& interface_broker) override {
    return std::make_unique<FakeWebDedicatedWorkerHostFactoryClient>(
        base::BindRepeating(
            &FakeWebDedicatedWorkerHostFactoryClientPlatformSupport::
                OnCreateWorkerHost,
            weak_factory_.GetWeakPtr()));
  }

  const std::optional<network::ParsedPermissionsPolicy>& last_allow_parameter()
      const {
    return last_allow_parameter_;
  }

 private:
  void OnCreateWorkerHost(
      const network::ParsedPermissionsPolicy& allow_parameter) {
    last_allow_parameter_ = allow_parameter;
  }

  std::optional<network::ParsedPermissionsPolicy> last_allow_parameter_;
  base::WeakPtrFactory<FakeWebDedicatedWorkerHostFactoryClientPlatformSupport>
      weak_factory_{this};
};

void DedicatedWorkerTest::SetUp() {
  PageTestBase::SetUp(gfx::Size());
  LocalDOMWindow* window = GetFrame().DomWindow();

  worker_object_ = MakeGarbageCollected<DedicatedWorker>(
      window, KURL("http://fake.url/"), WorkerOptions::Create(),
      [&](DedicatedWorker* worker) {
        auto* proxy =
            MakeGarbageCollected<DedicatedWorkerMessagingProxyForTest>(window,
                                                                       worker);
        worker_messaging_proxy_ = proxy;
        return proxy;
      });
  worker_object_->UpdateStateIfNeeded();
  worker_object_->EmulateStartForTesting();
}

void DedicatedWorkerTest::TearDown() {
  GetWorkerThread()->TerminateForTesting();
  GetWorkerThread()->WaitForShutdownForTesting();
}

DedicatedWorkerMessagingProxyForTest*
DedicatedWorkerTest::WorkerMessagingProxy() {
  return worker_messaging_proxy_.Get();
}

DedicatedWorkerThreadForTest* DedicatedWorkerTest::GetWorkerThread() {
  return worker_messaging_proxy_->GetDedicatedWorkerThread();
}

void DedicatedWorkerTest::RunOnWorkerThread(
    CrossThreadOnceFunction<void(ExecutionContext*)> task) {
  base::RunLoop run_loop;
  PostCrossThreadTaskAndReply(
      *GetWorkerThread()->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
      CrossThreadBindOnce(
          [](CrossThreadOnceFunction<void(ExecutionContext*)> task,
             DedicatedWorkerThreadForTest* worker_thread) {
            auto* execution_context = worker_thread->GlobalScope();
            std::move(task).Run(execution_context);
          },
          std::move(task), CrossThreadUnretained(GetWorkerThread())),
      CrossThreadOnceClosure(run_loop.QuitClosure()));
  run_loop.Run();
}

// static
void DedicatedWorkerTest::SetLastPendingErrorEventId(
    DedicatedWorkerGlobalScope* global_scope,
    uint64_t id) {
  global_scope->last_pending_error_event_id_ = id;
}

// static
uint64_t DedicatedWorkerTest::GetLastPendingErrorEventId(
    const DedicatedWorkerGlobalScope* global_scope) {
  return global_scope->last_pending_error_event_id_;
}

// static
bool DedicatedWorkerTest::HasPendingErrorEvent(
    const DedicatedWorkerGlobalScope* global_scope,
    uint64_t id) {
  return global_scope->pending_error_events_.Contains(id);
}

// static
wtf_size_t DedicatedWorkerTest::PendingErrorEventCount(
    const DedicatedWorkerGlobalScope* global_scope) {
  return global_scope->pending_error_events_.size();
}

void DedicatedWorkerTest::StartWorker(
    const String& source_code,
    std::unique_ptr<GlobalScopeCreationParams> params) {
  WorkerMessagingProxy()->StartWorker(source_code, std::move(params));
}

void DedicatedWorkerTest::WaitUntilWorkerIsRunning() {
  // Wait for the top-level script evaluation and
  // `DedicatedWorkerGlobalScope::Initialize()`, to avoid race conditions.
  static_cast<DedicatedWorkerObjectProxyForTest&>(
      WorkerMessagingProxy()->WorkerObjectProxy())
      .WaitUntilDidEvaluateTopLevelScript();
}

TEST_F(DedicatedWorkerTest, PendingActivity_NoActivityAfterContextDestroyed) {
  StartWorker();

  EXPECT_TRUE(WorkerMessagingProxy()->HasPendingActivity());

  // Destroying the context should result in no pending activities.
  WorkerMessagingProxy()->TerminateGlobalScope();
  EXPECT_FALSE(WorkerMessagingProxy()->HasPendingActivity());
}

TEST_F(DedicatedWorkerTest, UseCounter) {
  Page::InsertOrdinaryPageForTesting(&GetPage());
  StartWorker();
  WaitUntilWorkerIsRunning();

  // This feature is randomly selected.
  const WebFeature kFeature1 = WebFeature::kRequestFileSystem;
  const WebDXFeature kWebDXFeature1 = WebDXFeature::kCompressionStreams;

  // API use on the DedicatedWorkerGlobalScope should be recorded in UseCounter
  // on the Document.
  EXPECT_FALSE(GetDocument().IsUseCounted(kFeature1));
  {
    base::RunLoop loop;
    PostCrossThreadTask(
        *GetWorkerThread()->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
        CrossThreadBindOnce(&DedicatedWorkerThreadForTest::CountFeature,
                            CrossThreadUnretained(GetWorkerThread()), kFeature1,
                            CrossThreadBindOnce(loop.QuitClosure())));
    loop.Run();
  }
  EXPECT_TRUE(GetDocument().IsUseCounted(kFeature1));

  EXPECT_FALSE(GetDocument().IsWebDXFeatureCounted(kWebDXFeature1));
  {
    base::RunLoop loop;
    PostCrossThreadTask(
        *GetWorkerThread()->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
        CrossThreadBindOnce(&DedicatedWorkerThreadForTest::CountWebDXFeature,
                            CrossThreadUnretained(GetWorkerThread()),
                            kWebDXFeature1,
                            CrossThreadBindOnce(loop.QuitClosure())));
    loop.Run();
  }
  EXPECT_TRUE(GetDocument().IsWebDXFeatureCounted(kWebDXFeature1));

  // API use should be reported to the Document only one time. See comments in
  // DedicatedWorkerObjectProxyForTest::CountFeature.
  {
    base::RunLoop loop;
    PostCrossThreadTask(
        *GetWorkerThread()->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
        CrossThreadBindOnce(&DedicatedWorkerThreadForTest::CountFeature,
                            CrossThreadUnretained(GetWorkerThread()), kFeature1,
                            CrossThreadBindOnce(loop.QuitClosure())));
    loop.Run();
  }

  // This feature is randomly selected from Deprecation::deprecationMessage().
  const WebFeature kFeature2 = WebFeature::kPaymentInstruments;

  // Deprecated API use on the DedicatedWorkerGlobalScope should be recorded in
  // UseCounter on the Document.
  EXPECT_FALSE(GetDocument().IsUseCounted(kFeature2));
  {
    base::RunLoop loop;
    PostCrossThreadTask(
        *GetWorkerThread()->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
        CrossThreadBindOnce(&DedicatedWorkerThreadForTest::CountDeprecation,
                            CrossThreadUnretained(GetWorkerThread()), kFeature2,
                            CrossThreadBindOnce(loop.QuitClosure())));
    loop.Run();
  }
  EXPECT_TRUE(GetDocument().IsUseCounted(kFeature2));

  // API use should be reported to the Document only one time. See comments in
  // DedicatedWorkerObjectProxyForTest::CountDeprecation.
  {
    base::RunLoop loop;
    PostCrossThreadTask(
        *GetWorkerThread()->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
        CrossThreadBindOnce(&DedicatedWorkerThreadForTest::CountDeprecation,
                            CrossThreadUnretained(GetWorkerThread()), kFeature2,
                            CrossThreadBindOnce(loop.QuitClosure())));
    loop.Run();
  }
}

TEST_F(DedicatedWorkerTest, OffscreenCanvasTransferToWorkerUseCounter) {
  Page::InsertOrdinaryPageForTesting(&GetPage());
  StartWorker();

  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kOffscreenCanvasTransferToWorker));

  // Creating an OffscreenCanvas without placeholder on the main thread (window)
  // does not count.
  MakeGarbageCollected<OffscreenCanvas>(
      GetDocument().domWindow(), gfx::Size(10, 10), 0, 0, kInvalidDOMNodeId);
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kOffscreenCanvasTransferToWorker));

  // Creating an OffscreenCanvas with placeholder on the main thread does not
  // count.
  MakeGarbageCollected<OffscreenCanvas>(GetDocument().domWindow(),
                                        gfx::Size(10, 10), 1, 1, DOMNodeId{1});
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kOffscreenCanvasTransferToWorker));

  // Creating an OffscreenCanvas without placeholder on a worker thread does not
  // count.
  RunOnWorkerThread(
      CrossThreadBindOnce([](ExecutionContext* execution_context) {
        MakeGarbageCollected<OffscreenCanvas>(
            execution_context, gfx::Size(10, 10), 0, 0, kInvalidDOMNodeId);
      }));
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kOffscreenCanvasTransferToWorker));

  // Creating an OffscreenCanvas with placeholder on a worker thread (which
  // occurs when an offscreen canvas is transferred to a worker) counts.
  RunOnWorkerThread(
      CrossThreadBindOnce([](ExecutionContext* execution_context) {
        MakeGarbageCollected<OffscreenCanvas>(
            execution_context, gfx::Size(10, 10), 1, 1, DOMNodeId{1});
      }));

  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kOffscreenCanvasTransferToWorker));
}

TEST_F(DedicatedWorkerTest, TaskRunner) {
  base::RunLoop loop;
  StartWorker();

  PostCrossThreadTask(
      *GetWorkerThread()->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
      CrossThreadBindOnce(&DedicatedWorkerThreadForTest::TestTaskRunner,
                          CrossThreadUnretained(GetWorkerThread()),
                          CrossThreadBindOnce(loop.QuitClosure())));
  loop.Run();
}

namespace {

BlinkTransferableMessage MakeTransferableMessage(
    base::UnguessableToken agent_cluster_id) {
  BlinkTransferableMessage message;
  message.message = SerializedScriptValue::NullValue();
  message.sender_agent_cluster_id = agent_cluster_id;
  return message;
}

}  // namespace

TEST_F(DedicatedWorkerTest, DispatchMessageEventOnWorkerObject) {
  StartWorker();

  base::RunLoop run_loop;
  auto* wait = MakeGarbageCollected<WaitForEvent>();
  wait->AddEventListener(WorkerObject(), event_type_names::kMessage);
  wait->AddEventListener(WorkerObject(), event_type_names::kMessageerror);
  wait->AddCompletionClosure(run_loop.QuitClosure());

  auto message = MakeTransferableMessage(
      GetDocument().GetExecutionContext()->GetAgentClusterID());
  WorkerMessagingProxy()->PostMessageToWorkerObject(std::move(message));
  run_loop.Run();

  EXPECT_EQ(wait->GetLastEvent()->type(), event_type_names::kMessage);
}

TEST_F(DedicatedWorkerTest,
       DispatchMessageEventOnWorkerObject_CannotDeserialize) {
  StartWorker();

  base::RunLoop run_loop;
  auto* wait = MakeGarbageCollected<WaitForEvent>();
  wait->AddEventListener(WorkerObject(), event_type_names::kMessage);
  wait->AddEventListener(WorkerObject(), event_type_names::kMessageerror);
  wait->AddCompletionClosure(run_loop.QuitClosure());

  SerializedScriptValue::ScopedOverrideCanDeserializeInForTesting
      override_can_deserialize_in(base::BindLambdaForTesting(
          [&](const SerializedScriptValue&, ExecutionContext* execution_context,
              bool can_deserialize) {
            EXPECT_EQ(execution_context, GetFrame().DomWindow());
            EXPECT_TRUE(can_deserialize);
            return false;
          }));
  auto message = MakeTransferableMessage(
      GetDocument().GetExecutionContext()->GetAgentClusterID());
  WorkerMessagingProxy()->PostMessageToWorkerObject(std::move(message));
  run_loop.Run();

  EXPECT_EQ(wait->GetLastEvent()->type(), event_type_names::kMessageerror);
}

TEST_F(DedicatedWorkerTest, DispatchMessageEventOnWorkerGlobalScope) {
  StartWorker();

  AtomicString event_type;
  base::RunLoop run_loop_1;
  base::RunLoop run_loop_2;

  PostCrossThreadTask(
      *GetWorkerThread()->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
      CrossThreadBindOnce(
          [](DedicatedWorkerThreadForTest* worker_thread,
             AtomicString* event_type, CrossThreadOnceClosure quit_1,
             CrossThreadOnceClosure quit_2) {
            auto* global_scope = worker_thread->GlobalScope();
            auto* wait = MakeGarbageCollected<WaitForEvent>();
            wait->AddEventListener(global_scope, event_type_names::kMessage);
            wait->AddEventListener(global_scope,
                                   event_type_names::kMessageerror);
            wait->AddCompletionClosure(BindOnce(
                [](WaitForEvent* wait, AtomicString* event_type,
                   CrossThreadOnceClosure quit_closure) {
                  *event_type = wait->GetLastEvent()->type();
                  std::move(quit_closure).Run();
                },
                WrapPersistent(wait), Unretained(event_type),
                std::move(quit_2)));
            std::move(quit_1).Run();
          },
          CrossThreadUnretained(GetWorkerThread()),
          CrossThreadUnretained(&event_type),
          CrossThreadOnceClosure(run_loop_1.QuitClosure()),
          CrossThreadOnceClosure(run_loop_2.QuitClosure())));

  // Wait for the first run loop to quit, which signals that the event listeners
  // are registered. Then post the message and wait to be notified of the
  // result. Each run loop can only be used once.
  run_loop_1.Run();
  auto message = MakeTransferableMessage(
      GetDocument().GetExecutionContext()->GetAgentClusterID());
  WorkerMessagingProxy()->PostMessageToWorkerGlobalScope(std::move(message));
  run_loop_2.Run();

  EXPECT_EQ(event_type, event_type_names::kMessage);
}

TEST_F(DedicatedWorkerTest, TopLevelFrameSecurityOrigin) {
  ScopedTestingPlatformSupport<
      FakeWebDedicatedWorkerHostFactoryClientPlatformSupport>
      platform;
  const auto& script_url = WorkerMessagingProxy()->script_url();
  scoped_refptr<SecurityOrigin> security_origin =
      SecurityOrigin::Create(script_url);
  WorkerObject()
      ->GetExecutionContext()
      ->GetSecurityContext()
      .SetSecurityOriginForTesting(security_origin);
  StartWorker("", WorkerObject()->CreateGlobalScopeCreationParams(
                      script_url, script_url, mojo::NullReceiver(),
                      mojo::NullReceiver(), /*response_headers=*/nullptr));
  WaitUntilWorkerIsRunning();
  base::RunLoop run_loop;

  PostCrossThreadTask(
      *GetWorkerThread()->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
      CrossThreadBindOnce(
          [](DedicatedWorkerThreadForTest* worker_thread,
             CrossThreadOnceClosure quit, const SecurityOrigin* security_origin,
             const KURL& script_url) {
            // Check the worker's top level frame security origin.
            auto* worker_global_scope =
                static_cast<WorkerGlobalScope*>(worker_thread->GlobalScope());
            ASSERT_TRUE(worker_global_scope->top_level_frame_security_origin());
            EXPECT_TRUE(worker_global_scope->top_level_frame_security_origin()
                            ->IsSameOriginDomainWith(security_origin));

            // Create a nested worker and check the top level frame security
            // origin of the GlobalScopeCreationParams.
            {
              auto* nested_worker_object =
                  MakeGarbageCollected<DedicatedWorker>(
                      worker_global_scope, script_url, WorkerOptions::Create());
              nested_worker_object->UpdateStateIfNeeded();

              auto nested_worker_params =
                  nested_worker_object->CreateGlobalScopeCreationParams(
                      script_url, script_url, mojo::NullReceiver(),
                      mojo::NullReceiver(), /*response_headers=*/nullptr);
              ASSERT_TRUE(
                  nested_worker_params->top_level_frame_security_origin);
              EXPECT_TRUE(nested_worker_params->top_level_frame_security_origin
                              ->IsSameOriginDomainWith(security_origin));
            }
            std::move(quit).Run();
          },
          CrossThreadUnretained(GetWorkerThread()),
          CrossThreadOnceClosure(run_loop.QuitClosure()),
          CrossThreadUnretained(WorkerObject()
                                    ->GetExecutionContext()
                                    ->GetSecurityContext()
                                    .GetSecurityOrigin()),
          script_url));
  run_loop.Run();
}

TEST_F(DedicatedWorkerTest,
       DispatchMessageEventOnWorkerGlobalScope_CannotDeserialize) {
  StartWorker();

  AtomicString event_type;
  base::RunLoop run_loop_1;
  base::RunLoop run_loop_2;

  auto* worker_thread = GetWorkerThread();
  SerializedScriptValue::ScopedOverrideCanDeserializeInForTesting
      override_can_deserialize_in(base::BindLambdaForTesting(
          [&](const SerializedScriptValue&, ExecutionContext* execution_context,
              bool can_deserialize) {
            EXPECT_EQ(execution_context, worker_thread->GlobalScope());
            EXPECT_TRUE(can_deserialize);
            return false;
          }));

  PostCrossThreadTask(
      *GetWorkerThread()->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
      CrossThreadBindOnce(
          [](DedicatedWorkerThreadForTest* worker_thread,
             AtomicString* event_type, CrossThreadOnceClosure quit_1,
             CrossThreadOnceClosure quit_2) {
            auto* global_scope = worker_thread->GlobalScope();
            auto* wait = MakeGarbageCollected<WaitForEvent>();
            wait->AddEventListener(global_scope, event_type_names::kMessage);
            wait->AddEventListener(global_scope,
                                   event_type_names::kMessageerror);
            wait->AddCompletionClosure(BindOnce(
                [](WaitForEvent* wait, AtomicString* event_type,
                   CrossThreadOnceClosure quit_closure) {
                  *event_type = wait->GetLastEvent()->type();
                  std::move(quit_closure).Run();
                },
                WrapPersistent(wait), Unretained(event_type),
                std::move(quit_2)));
            std::move(quit_1).Run();
          },
          CrossThreadUnretained(worker_thread),
          CrossThreadUnretained(&event_type),
          CrossThreadOnceClosure(run_loop_1.QuitClosure()),
          CrossThreadOnceClosure(run_loop_2.QuitClosure())));

  // Wait for the first run loop to quit, which signals that the event listeners
  // are registered. Then post the message and wait to be notified of the
  // result. Each run loop can only be used once.
  run_loop_1.Run();
  auto message = MakeTransferableMessage(
      GetDocument().GetExecutionContext()->GetAgentClusterID());
  WorkerMessagingProxy()->PostMessageToWorkerGlobalScope(std::move(message));
  run_loop_2.Run();

  EXPECT_EQ(event_type, event_type_names::kMessageerror);
}

TEST_F(DedicatedWorkerTest, PostCustomEventWithString) {
  V8TestingScope v8_scope;
  ScriptState* script_state = v8_scope.GetScriptState();

  StartWorker();
  WaitUntilWorkerIsRunning();

  base::RunLoop run_loop;
  HeapVector<ScriptObject> transfer;
  CustomEventWithData* event = nullptr;
  String data = "postEventWithDataTesting";
  WorkerObject()->PostCustomEvent(
      TaskType::kPostedMessage, script_state,
      CustomEventFactoryCallback(run_loop.QuitClosure(), &event),
      CustomEventFactoryErrorCallback(run_loop.QuitClosure()),
      CreateStringScriptValue(script_state, data), transfer,
      v8_scope.GetExceptionState());
  run_loop.Run();

  ASSERT_NE(event, nullptr);
  EXPECT_EQ(event->type(), kCustomEventName);
  v8::Local<v8::Value> value =
      event->DataAsSerializedScriptValue()->Deserialize(
          v8_scope.GetIsolate(), SerializedScriptValue::DeserializeOptions());
  String result;
  ScriptValue(v8_scope.GetIsolate(), value).ToString(result);
  EXPECT_EQ(result, data);
}

TEST_F(DedicatedWorkerTest, PostCustomEventWithNumber) {
  V8TestingScope v8_scope;
  ScriptState* script_state = v8_scope.GetScriptState();

  StartWorker();
  WaitUntilWorkerIsRunning();

  base::RunLoop run_loop;
  HeapVector<ScriptObject> transfer;
  CustomEventWithData* event = nullptr;
  const double kNumber = 2.34;
  v8::Local<v8::Value> v8_number =
      v8::Number::New(v8_scope.GetIsolate(), kNumber);

  WorkerObject()->PostCustomEvent(
      TaskType::kPostedMessage, script_state,
      CustomEventFactoryCallback(run_loop.QuitClosure(), &event),
      CustomEventFactoryErrorCallback(run_loop.QuitClosure()),
      ScriptValue(script_state->GetIsolate(), v8_number), transfer,
      v8_scope.GetExceptionState());
  run_loop.Run();

  ASSERT_NE(event, nullptr);
  EXPECT_EQ(event->type(), kCustomEventName);
  v8::Local<v8::Value> value =
      static_cast<CustomEventWithData*>(event)
          ->DataAsSerializedScriptValue()
          ->Deserialize(v8_scope.GetIsolate(),
                        SerializedScriptValue::DeserializeOptions());
  EXPECT_EQ(ScriptValue(v8_scope.GetIsolate(), value)
                .V8Value()
                .As<v8::Number>()
                ->Value(),
            kNumber);
}

TEST_F(DedicatedWorkerTest, PostCustomEventBeforeWorkerStarts) {
  V8TestingScope v8_scope;
  ScriptState* script_state = v8_scope.GetScriptState();

  base::RunLoop run_loop;
  HeapVector<ScriptObject> transfer;
  CustomEventWithData* event = nullptr;
  String data = "postEventWithDataTesting";
  WorkerObject()->PostCustomEvent(
      TaskType::kPostedMessage, script_state,
      CustomEventFactoryCallback(run_loop.QuitClosure(), &event),
      CustomEventFactoryErrorCallback(run_loop.QuitClosure()),
      CreateStringScriptValue(script_state, data), transfer,
      v8_scope.GetExceptionState());

  StartWorker();
  WaitUntilWorkerIsRunning();
  run_loop.Run();
  ASSERT_NE(event, nullptr);

  EXPECT_EQ(event->type(), kCustomEventName);
  v8::Local<v8::Value> value =
      event->DataAsSerializedScriptValue()->Deserialize(
          v8_scope.GetIsolate(), SerializedScriptValue::DeserializeOptions());
  String result;
  EXPECT_TRUE(ScriptValue(v8_scope.GetIsolate(), value).ToString(result));
  EXPECT_EQ(result, data);
}

TEST_F(DedicatedWorkerTest, PostCustomEventWithPort) {
  V8TestingScope v8_scope;
  ScriptState* script_state = v8_scope.GetScriptState();

  StartWorker();
  WaitUntilWorkerIsRunning();

  MessageChannel* channel =
      MakeGarbageCollected<MessageChannel>(v8_scope.GetExecutionContext());
  ScriptObject script_object =
      ScriptObject::From(v8_scope.GetScriptState(), channel->port1());
  HeapVector<ScriptObject> transfer = {script_object};
  CustomEventWithData* event = nullptr;
  base::RunLoop run_loop;

  WorkerObject()->PostCustomEvent(
      TaskType::kPostedMessage, script_state,
      CustomEventWithPortsFactoryCallback(run_loop.QuitClosure(), &event),
      CustomEventFactoryErrorCallback(run_loop.QuitClosure()), script_object,
      transfer, v8_scope.GetExceptionState());
  run_loop.Run();

  ASSERT_NE(event, nullptr);
  EXPECT_EQ(event->type(), kCustomEventName);
  ASSERT_FALSE(event->ports()->empty());
  EXPECT_NE(event->ports()->at(0), nullptr);
}

TEST_F(DedicatedWorkerTest, PostCustomEventCannotDeserialize) {
  V8TestingScope v8_scope;
  ScriptState* script_state = v8_scope.GetScriptState();

  StartWorker();
  WaitUntilWorkerIsRunning();

  auto* worker_thread = GetWorkerThread();
  SerializedScriptValue::ScopedOverrideCanDeserializeInForTesting
      override_can_deserialize_in(base::BindLambdaForTesting(
          [&](const SerializedScriptValue&, ExecutionContext* execution_context,
              bool can_deserialize) {
            EXPECT_EQ(execution_context, worker_thread->GlobalScope());
            EXPECT_TRUE(can_deserialize);
            return false;
          }));
  base::RunLoop run_loop;
  HeapVector<ScriptObject> transfer;
  String data = "postEventWithDataTesting";
  Event* event = nullptr;
  WorkerObject()->PostCustomEvent(
      TaskType::kPostedMessage, script_state,
      CustomEventFactoryCallback(run_loop.QuitClosure()),
      CustomEventFactoryErrorCallback(run_loop.QuitClosure(), &event),
      CreateStringScriptValue(script_state, data), transfer,
      v8_scope.GetExceptionState());
  run_loop.Run();
  EXPECT_EQ(event->type(), kCustomErrorEventName);
}

TEST_F(DedicatedWorkerTest, PostCustomEventNoMessage) {
  V8TestingScope v8_scope;
  ScriptState* script_state = v8_scope.GetScriptState();

  StartWorker();
  WaitUntilWorkerIsRunning();

  base::RunLoop run_loop;
  HeapVector<ScriptObject> transfer;
  CustomEventWithData* event = nullptr;

  WorkerObject()->PostCustomEvent(
      TaskType::kPostedMessage, script_state,
      CustomEventFactoryCallback(run_loop.QuitClosure(), &event),
      CustomEventFactoryErrorCallback(run_loop.QuitClosure()), ScriptValue(),
      transfer, v8_scope.GetExceptionState());
  run_loop.Run();

  ASSERT_NE(event, nullptr);
  EXPECT_EQ(event->type(), kCustomEventName);
  EXPECT_EQ(event->DataAsSerializedScriptValue(), nullptr);
  EXPECT_EQ(event->ports(), nullptr);
}

namespace {

// Calls PrepareRequest() of a WorkerFetchContext on the worker thread and
// checks where the context User-Agent ends up.
void CheckPrepareRequestUserAgent(DedicatedWorkerThreadForTest* worker_thread,
                                  bool feature_enabled) {
  base::RunLoop run_loop;
  PostCrossThreadTask(
      *worker_thread->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
      CrossThreadBindOnce(
          [](DedicatedWorkerThreadForTest* worker_thread, bool feature_enabled,
             CrossThreadOnceClosure quit_closure) {
            auto* global_scope =
                To<WorkerGlobalScope>(worker_thread->GlobalScope());
            const KURL worker_url("http://a.test/worker.js");
            auto* settings_object =
                MakeGarbageCollected<FetchClientSettingsObjectSnapshot>(
                    worker_url, worker_url, SecurityOrigin::Create(worker_url),
                    mojom::blink::PolicyContainerPolicies::New(), String(),
                    HttpsState::kNone, AllowedByNosniff::MimeTypeCheck::kStrict,
                    mojom::blink::InsecureRequestPolicy::
                        kLeaveInsecureRequestsAlone,
                    FetchClientSettingsObject::InsecureNavigationsSet());
            auto& properties =
                MakeGarbageCollected<TestResourceFetcherProperties>(
                    *settings_object)
                    ->MakeDetachable();
            auto* fetch_context = MakeGarbageCollected<WorkerFetchContext>(
                properties, *global_scope,
                base::MakeRefCounted<EmptyWebWorkerFetchContext>(),
                /*subresource_filter=*/nullptr,
                *global_scope->GetContentSecurityPolicy(),
                *MakeGarbageCollected<NullWorkerResourceTimingNotifier>());

            ResourceRequest request(KURL("http://b.test/script.js"));
            ResourceLoaderOptions options(nullptr);
            WebScopedVirtualTimePauser virtual_time_pauser;
            fetch_context->PrepareRequest(request, options, virtual_time_pauser,
                                          ResourceType::kScript);

            EXPECT_FALSE(global_scope->UserAgent().empty());
            EXPECT_EQ(global_scope->UserAgent(), fetch_context->UserAgent());
            if (feature_enabled) {
              EXPECT_EQ(AtomicString(global_scope->UserAgent()),
                        request.ContentUserAgent());
              EXPECT_EQ(g_null_atom,
                        request.HttpHeaderField(http_names::kUserAgent));
            } else {
              EXPECT_EQ(g_null_atom, request.ContentUserAgent());
              EXPECT_EQ(AtomicString(global_scope->UserAgent()),
                        request.HttpHeaderField(http_names::kUserAgent));
            }

            std::move(quit_closure).Run();
          },
          CrossThreadUnretained(worker_thread), feature_enabled,
          CrossThreadOnceClosure(run_loop.QuitClosure())));
  run_loop.Run();
}

}  // namespace

// Tests that PrepareRequest() stores the worker's User-Agent as
// content_user_agent and leaves the User-Agent header unset when the feature
// is enabled.
TEST_F(DedicatedWorkerTest, PrepareRequestSetsContentUserAgent) {
  ScopedAllowUserAgentHeaderFromScriptForTest allow_user_agent(true);
  StartWorker();
  WaitUntilWorkerIsRunning();
  CheckPrepareRequestUserAgent(GetWorkerThread(), /*feature_enabled=*/true);
}

// Tests that PrepareRequest() stores the worker's User-Agent in the request
// headers when the feature is disabled.
TEST_F(DedicatedWorkerTest, PrepareRequestSetsUserAgentHeader) {
  ScopedAllowUserAgentHeaderFromScriptForTest allow_user_agent(false);
  StartWorker();
  WaitUntilWorkerIsRunning();
  CheckPrepareRequestUserAgent(GetWorkerThread(), /*feature_enabled=*/false);
}

TEST_F(DedicatedWorkerTest, SubresourceWithEmbeddedCredentials) {
  StartWorker();
  WaitUntilWorkerIsRunning();

  base::RunLoop run_loop;
  PostCrossThreadTask(
      *GetWorkerThread()->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
      CrossThreadBindOnce(
          [](DedicatedWorkerThreadForTest* worker_thread,
             CrossThreadOnceClosure quit_closure) {
            auto* global_scope =
                To<WorkerGlobalScope>(worker_thread->GlobalScope());

            // Set up a WorkerFetchContext whose worker URL carries embedded
            // credentials.
            const KURL worker_url("http://user:pass@a.test/worker.js");
            scoped_refptr<const SecurityOrigin> origin =
                SecurityOrigin::Create(worker_url);
            auto* settings_object =
                MakeGarbageCollected<FetchClientSettingsObjectSnapshot>(
                    worker_url, worker_url, origin,
                    mojom::blink::PolicyContainerPolicies::New(), String(),
                    HttpsState::kNone, AllowedByNosniff::MimeTypeCheck::kStrict,
                    mojom::blink::InsecureRequestPolicy::
                        kLeaveInsecureRequestsAlone,
                    FetchClientSettingsObject::InsecureNavigationsSet());
            auto& properties =
                MakeGarbageCollected<TestResourceFetcherProperties>(
                    *settings_object)
                    ->MakeDetachable();
            auto* fetch_context = MakeGarbageCollected<WorkerFetchContext>(
                properties, *global_scope,
                base::MakeRefCounted<EmptyWebWorkerFetchContext>(),
                /*subresource_filter=*/nullptr,
                *global_scope->GetContentSecurityPolicy(),
                *MakeGarbageCollected<NullWorkerResourceTimingNotifier>());

            ResourceRequest script_request;
            script_request.SetRequestContext(
                mojom::blink::RequestContextType::SCRIPT);

            // A same-origin URL with credentials matching the worker's URL
            // should be allowed.
            EXPECT_FALSE(
                fetch_context->ShouldBlockFetchAsCredentialedSubresource(
                    script_request, KURL("http://user:pass@a.test/script.js")));

            // A same-origin URL with non-matching embedded credentials must be
            // blocked.
            EXPECT_TRUE(
                fetch_context->ShouldBlockFetchAsCredentialedSubresource(
                    script_request,
                    KURL("http://wrong:pass@a.test/script.js")));

            // A cross-origin URL must be blocked even when its credentials
            // match the worker's URL.
            EXPECT_TRUE(
                fetch_context->ShouldBlockFetchAsCredentialedSubresource(
                    script_request, KURL("http://user:pass@b.test/script.js")));

            // A subresource request without embedded credentials should be
            // allowed.
            EXPECT_FALSE(
                fetch_context->ShouldBlockFetchAsCredentialedSubresource(
                    script_request, KURL("http://b.test/script.js")));

            // An XMLHTTPRequest with embedded credentials should be allowed.
            ResourceRequest xhr_request;
            xhr_request.SetRequestContext(
                mojom::blink::RequestContextType::XML_HTTP_REQUEST);
            EXPECT_FALSE(
                fetch_context->ShouldBlockFetchAsCredentialedSubresource(
                    xhr_request, KURL("http://user:pass@b.test/script.js")));

            std::move(quit_closure).Run();
          },
          CrossThreadUnretained(GetWorkerThread()),
          CrossThreadOnceClosure(run_loop.QuitClosure())));
  run_loop.Run();
}

class DedicatedWorkerDocumentPolicyTest
    : public DedicatedWorkerTest,
      public testing::WithParamInterface<bool> {
 public:
  bool IsFeatureEnabled() const { return GetParam(); }
};

INSTANTIATE_TEST_SUITE_P(DocumentPolicyFeature,
                         DedicatedWorkerDocumentPolicyTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "FeatureEnabled"
                                             : "FeatureDisabled";
                         });

// Test that Document-Policy is set in DedicatedWorker.
TEST_P(DedicatedWorkerDocumentPolicyTest, DocumentPolicyInDedicatedWorker) {
  ScopedDocumentPolicyInDedicatedWorkerForTest scoped_feature(
      IsFeatureEnabled());

  StartWorker();
  WaitUntilWorkerIsRunning();

  base::RunLoop run_loop;
  bool has_document_policy = false;

  PostCrossThreadTask(
      *GetWorkerThread()->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
      CrossThreadBindOnce(
          [](base::RepeatingClosure quit_closure, bool* out_has_policy,
             DedicatedWorkerThreadForTest* worker_thread) {
            DedicatedWorkerGlobalScope* global_scope =
                To<DedicatedWorkerGlobalScope>(worker_thread->GlobalScope());
            EXPECT_NE(global_scope, nullptr);
            *out_has_policy =
                (global_scope->GetSecurityContext().GetDocumentPolicy() !=
                 nullptr);
            quit_closure.Run();
          },
          run_loop.QuitClosure(), CrossThreadUnretained(&has_document_policy),
          CrossThreadUnretained(GetWorkerThread())));

  run_loop.Run();
  EXPECT_EQ(has_document_policy, IsFeatureEnabled());
}

// Test that a local-scheme (blob:) dedicated worker inherits the creator's
// Document Policy, mirroring how Content-Security-Policy is inherited for such
// workers. Network-scheme workers instead apply the policy parsed from the
// response headers (exercised by DocumentPolicyInDedicatedWorker, which uses
// the network URL http://fake.url/).
TEST_F(DedicatedWorkerTest, DocumentPolicyInheritedForLocalSchemeWorker) {
  ScopedDocumentPolicyInDedicatedWorkerForTest scoped_feature(true);

  // The creator declares a non-default `force-load-at-top` policy (default:
  // false). This feature is used because it is a purely declarative boolean
  // policy: it exercises the inheritance plumbing this CL adds without pulling
  // in feature-specific machinery (e.g. `js-profiling` would spin up a
  // ProfilerGroup on the worker isolate), keeping the test focused on the
  // policy-container inheritance branch.
  DocumentPolicy::ParsedDocumentPolicy creator_policy;
  creator_policy.feature_state[mojom::DocumentPolicyFeature::kForceLoadAtTop] =
      PolicyValue::CreateBool(true);

  // Start a blob: (local scheme) worker so the inheritance branch runs.
  WorkerMessagingProxy()->StartWorkerWithCreatorDocumentPolicy(
      KURL("blob:http://fake.url/de305d54-75b4-431b-adb2-eb6b9e546014"),
      creator_policy);
  WaitUntilWorkerIsRunning();

  base::RunLoop run_loop;
  bool force_load_at_top_enabled = false;

  PostCrossThreadTask(
      *GetWorkerThread()->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
      CrossThreadBindOnce(
          [](base::RepeatingClosure quit_closure, bool* out_enabled,
             DedicatedWorkerThreadForTest* worker_thread) {
            DedicatedWorkerGlobalScope* global_scope =
                To<DedicatedWorkerGlobalScope>(worker_thread->GlobalScope());
            EXPECT_NE(global_scope, nullptr);
            if (!global_scope) {
              quit_closure.Run();
              return;
            }
            const DocumentPolicy* document_policy =
                global_scope->GetSecurityContext().GetDocumentPolicy();
            EXPECT_NE(document_policy, nullptr);
            if (!document_policy) {
              quit_closure.Run();
              return;
            }
            *out_enabled = document_policy->IsFeatureEnabled(
                mojom::DocumentPolicyFeature::kForceLoadAtTop);
            quit_closure.Run();
          },
          run_loop.QuitClosure(),
          CrossThreadUnretained(&force_load_at_top_enabled),
          CrossThreadUnretained(GetWorkerThread())));

  run_loop.Run();

  // The worker inherited the creator's `force-load-at-top` policy rather than
  // falling back to the feature's default (false).
  EXPECT_TRUE(force_load_at_top_enabled);
}

class DedicatedWorkersDisabledLocalFrameClient : public EmptyLocalFrameClient {
 public:
  bool AreDedicatedWorkersDisabled() const override { return true; }
};

class DedicatedWorkerDisabledTest : public PageTestBase {
 public:
  void SetUp() override {
    client_ = MakeGarbageCollected<DedicatedWorkersDisabledLocalFrameClient>();
    PageTestBase::SetupPageWithClients(nullptr, client_);
  }

 private:
  Persistent<DedicatedWorkersDisabledLocalFrameClient> client_;
};

TEST_F(DedicatedWorkerDisabledTest, DedicatedWorkerDisabledInFrame) {
  NavigateTo(KURL("https://example.com/"));
  DummyExceptionStateForTesting exception_state;
  DedicatedWorker* worker = DedicatedWorker::Create(
      ToScriptStateForMainWorld(&GetFrame()),
      MakeGarbageCollected<V8UnionTrustedScriptURLOrUSVString>(
          "https://example.com/worker.js"),
      WorkerOptions::Create(), exception_state);
  EXPECT_FALSE(worker);
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(exception_state.Code(),
            ToExceptionCode(DOMExceptionCode::kSecurityError));
}

namespace {

// Counts how many times it has been invoked.
class CountingEventListener final : public NativeEventListener {
 public:
  void Invoke(ExecutionContext*, Event*) override { ++count_; }
  int count() const { return count_; }

 private:
  int count_ = 0;
};

}  // namespace

class DedicatedWorkerConstructorTestBase : public PageTestBase {
 protected:
  void SetUp() override {
    PageTestBase::SetUp(gfx::Size());
    Page::InsertOrdinaryPageForTesting(&GetPage());
    NavigateTo(KURL("https://example.test/"));
  }

  DedicatedWorker* CreateWorker(const String& url,
                                ExceptionState& exception_state) {
    return DedicatedWorker::Create(
        ToScriptStateForMainWorld(&GetFrame()),
        MakeGarbageCollected<V8UnionTrustedScriptURLOrUSVString>(url),
        WorkerOptions::Create(), exception_state);
  }
};

TEST_F(DedicatedWorkerConstructorTestBase,
       StorageRestrictedIsolatedWorldBlocksWorkerCreation) {
  constexpr int32_t kBlockedWorldId = 34;
  WebIsolatedWorldInfo info;
  info.is_restricted = true;
  SetIsolatedWorldInfo(kBlockedWorldId, info);
  base::ScopedClosureRunner reset_world(base::BindOnce([] {
    SetIsolatedWorldInfo(kBlockedWorldId, WebIsolatedWorldInfo());
    ClearIsolatedWorldRestrictionForTesting(kBlockedWorldId);
  }));

  LocalFrame& frame = GetFrame();
  ScriptState* main_state = ToScriptStateForMainWorld(&frame);
  ScriptState* blocked_state =
      ToScriptState(&frame, *DOMWrapperWorld::EnsureIsolatedWorld(
                                main_state->GetIsolate(), kBlockedWorldId));
  {
    ScriptState::Scope scope(blocked_state);
    DummyExceptionStateForTesting dedicated_ec;
    auto* url = MakeGarbageCollected<V8UnionTrustedScriptURLOrUSVString>(
        "https://example.test/worker.js");
    EXPECT_EQ(DedicatedWorker::Create(blocked_state, url,
                                      WorkerOptions::Create(), dedicated_ec),
              nullptr);
    EXPECT_EQ(dedicated_ec.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kSecurityError);
    EXPECT_EQ(dedicated_ec.Message(),
              "Worker creation is disabled in this isolated world.");
  }
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kWorkerStart));
}

class DedicatedWorkerConstructorTest
    : public DedicatedWorkerConstructorTestBase,
      public testing::WithParamInterface<bool> {
 public:
  DedicatedWorkerConstructorTest() : scoped_feature_(IsFeatureEnabled()) {}

 protected:
  bool IsFeatureEnabled() { return GetParam(); }

  bool IsCrossOriginBlockedUseCounted() {
    return GetDocument().IsUseCounted(
        WebFeature::kWorkerScriptURLFetchBlockedByCrossOrigin);
  }

  bool IsCSPBlockedUseCounted() {
    return GetDocument().IsUseCounted(WebFeature::kCSPBlockedWorkerCreation);
  }

 private:
  ScopedNoSynchronousThrowForCrossOriginBlockedWorkerForTest scoped_feature_;
};

INSTANTIATE_TEST_SUITE_P(All, DedicatedWorkerConstructorTest, testing::Bool());

TEST_P(DedicatedWorkerConstructorTest, CrossOriginScriptURL) {
  ScopedTestingPlatformSupport<
      FakeWebDedicatedWorkerHostFactoryClientPlatformSupport>
      platform;

  DummyExceptionStateForTesting exception_state;
  DedicatedWorker* worker =
      CreateWorker("https://cross-origin.test/worker.js", exception_state);

  EXPECT_TRUE(IsCrossOriginBlockedUseCounted());

  if (!IsFeatureEnabled()) {
    // With the feature disabled, the worker construction is blocked by a
    // security exception from cross-origin violation.
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(DOMExceptionCode::kSecurityError,
              exception_state.CodeAs<DOMExceptionCode>());
    EXPECT_FALSE(worker);
    return;
  }

  // With the feature enabled, the cross-origin violation does not throw
  // a security exception. Instead, it dispatches an error event.
  EXPECT_FALSE(exception_state.HadException());
  ASSERT_TRUE(worker);

  auto* counter = MakeGarbageCollected<CountingEventListener>();
  worker->addEventListener(event_type_names::kError, counter);

  // Wait until the cross-origin violation event is dispatched.
  auto* waiter =
      MakeGarbageCollected<WaitForEvent>(worker, event_type_names::kError);
  Event* cross_origin_violation_event = waiter->GetLastEvent();
  ASSERT_TRUE(cross_origin_violation_event);
  EXPECT_TRUE(cross_origin_violation_event->HasInterface(
      event_interface_names::kEvent));

  // Flush any remaining tasks to make sure no more error event is dispatched.
  test::RunPendingTasks();
  EXPECT_EQ(1, counter->count());
}

TEST_P(DedicatedWorkerConstructorTest, CountsCrossOriginBlockedOverCSP) {
  ScopedTestingPlatformSupport<
      FakeWebDedicatedWorkerHostFactoryClientPlatformSupport>
      platform;

  // CSP blocks worker script fetching.
  NavigateTo(KURL("https://example.test/"),
             {{"Content-Security-Policy", "worker-src 'none'"}});

  {
    // Check a CSP violation dispatches an error event.
    DummyExceptionStateForTesting exception_state;
    DedicatedWorker* worker =
        CreateWorker("https://example.test/worker.js", exception_state);

    EXPECT_FALSE(IsCrossOriginBlockedUseCounted());
    EXPECT_TRUE(IsCSPBlockedUseCounted());

    // CSP violation does not throw exception during worker creation.
    EXPECT_FALSE(exception_state.HadException());
    ASSERT_TRUE(worker);

    auto* counter = MakeGarbageCollected<CountingEventListener>();
    worker->addEventListener(event_type_names::kError, counter);

    // Wait until the CSP violation event is dispatched.
    auto* waiter =
        MakeGarbageCollected<WaitForEvent>(worker, event_type_names::kError);
    Event* csp_violation_event = waiter->GetLastEvent();
    ASSERT_TRUE(csp_violation_event);
    EXPECT_TRUE(
        csp_violation_event->HasInterface(event_interface_names::kEvent));

    // Flush any remaining tasks to make sure no more error event is dispatched.
    test::RunPendingTasks();
    EXPECT_EQ(1, counter->count());
  }

  GetDocument().ClearUseCounterForTesting(
      WebFeature::kWorkerScriptURLFetchBlockedByCrossOrigin);
  GetDocument().ClearUseCounterForTesting(
      WebFeature::kCSPBlockedWorkerCreation);

  {
    // Check cross-origin violation takes precedence over CSP violation.
    DummyExceptionStateForTesting exception_state;
    DedicatedWorker* worker =
        CreateWorker("https://cross-origin.test/worker.js", exception_state);

    EXPECT_TRUE(IsCrossOriginBlockedUseCounted());
    EXPECT_FALSE(IsCSPBlockedUseCounted());

    if (!IsFeatureEnabled()) {
      // With the feature disabled, the worker construction is blocked
      // by a security exception from cross-origin violation.
      EXPECT_TRUE(exception_state.HadException());
      EXPECT_EQ(DOMExceptionCode::kSecurityError,
                exception_state.CodeAs<DOMExceptionCode>());
      EXPECT_FALSE(worker);
      return;
    }

    // With the feature enabled, the cross-origin violation does not throw
    // a security exception. Instead, it dispatches an error event.
    EXPECT_FALSE(exception_state.HadException());
    ASSERT_TRUE(worker);

    auto* counter = MakeGarbageCollected<CountingEventListener>();
    worker->addEventListener(event_type_names::kError, counter);

    // Wait until the cross-origin violation event is dispatched.
    auto* waiter =
        MakeGarbageCollected<WaitForEvent>(worker, event_type_names::kError);
    Event* cross_origin_violation_event = waiter->GetLastEvent();
    ASSERT_TRUE(cross_origin_violation_event);
    EXPECT_TRUE(cross_origin_violation_event->HasInterface(
        event_interface_names::kEvent));

    // Flush any remaining tasks to make sure no more error event is dispatched.
    test::RunPendingTasks();
    EXPECT_EQ(1, counter->count());
  }
}

TEST_P(DedicatedWorkerConstructorTest, DataURLScriptURLDoesNotThrow) {
  ScopedTestingPlatformSupport<
      FakeWebDedicatedWorkerHostFactoryClientPlatformSupport>
      platform;

  DummyExceptionStateForTesting exception_state;
  DedicatedWorker* worker = CreateWorker(
      "data:application/javascript,// Do nothing", exception_state);

  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(worker);
  EXPECT_FALSE(IsCrossOriginBlockedUseCounted());
}

TEST_P(DedicatedWorkerConstructorTest, UnparsableScriptURLThrowsSyntaxError) {
  ScopedTestingPlatformSupport<
      FakeWebDedicatedWorkerHostFactoryClientPlatformSupport>
      platform;

  DummyExceptionStateForTesting exception_state;
  DedicatedWorker* worker =
      CreateWorker("http://invalid:123$", exception_state);

  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(DOMExceptionCode::kSyntaxError,
            exception_state.CodeAs<DOMExceptionCode>());
  EXPECT_FALSE(worker);
  EXPECT_FALSE(IsCrossOriginBlockedUseCounted());
}

class DedicatedWorkerEarlyAbortTest
    : public DedicatedWorkerConstructorTestBase {
 protected:
  void StartWorker(DedicatedWorker* worker) { worker->Start(); }
};

TEST_F(DedicatedWorkerEarlyAbortTest,
       CrossOriginBlockedDoesNotFireSynchronousErrorAndDoesNotLeak) {
  ScopedNoSynchronousThrowForCrossOriginBlockedWorkerForTest scoped_feature(
      true);
  ScopedTestingPlatformSupport<
      FakeWebDedicatedWorkerHostFactoryClientPlatformSupport>
      platform;

  const int initial_proxy_count = ThreadedMessagingProxyBase::ProxyCount();
  Persistent<CountingEventListener> counter =
      MakeGarbageCollected<CountingEventListener>();
  WeakPersistent<DedicatedWorker> weak_worker;
  {
    DedicatedWorker* worker = MakeGarbageCollected<DedicatedWorker>(
        GetFrame().DomWindow(), KURL("https://cross-origin.test/worker.js"),
        WorkerOptions::Create());
    worker->UpdateStateIfNeeded();
    worker->addEventListener(event_type_names::kError, counter.Get());
    StartWorker(worker);
    EXPECT_EQ(counter->count(), 0);
    weak_worker = worker;
  }

  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_TRUE(weak_worker);

  test::RunPendingTasks();
  EXPECT_EQ(counter->count(), 1);

  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_FALSE(weak_worker);
  EXPECT_EQ(ThreadedMessagingProxyBase::ProxyCount(), initial_proxy_count);
}

TEST_F(DedicatedWorkerEarlyAbortTest,
       CSPBlockedDoesNotFireSynchronousErrorEvent) {
  ScopedTestingPlatformSupport<
      FakeWebDedicatedWorkerHostFactoryClientPlatformSupport>
      platform;

  NavigateTo(KURL("https://example.test/"),
             {{"Content-Security-Policy", "worker-src 'none'"}});

  DedicatedWorker* worker = MakeGarbageCollected<DedicatedWorker>(
      GetFrame().DomWindow(), KURL("https://example.test/worker.js"),
      WorkerOptions::Create());
  worker->UpdateStateIfNeeded();

  auto* counter = MakeGarbageCollected<CountingEventListener>();
  worker->addEventListener(event_type_names::kError, counter);

  StartWorker(worker);
  // No error event should be dispatched synchronously during Start().
  EXPECT_EQ(counter->count(), 0);

  test::RunPendingTasks();
  EXPECT_EQ(counter->count(), 1);
  EXPECT_FALSE(worker->HasPendingActivity());
}

TEST_F(DedicatedWorkerEarlyAbortTest,
       CSPBlockedUnreferencedWorkerFiresErrorAndDoesNotLeak) {
  ScopedTestingPlatformSupport<
      FakeWebDedicatedWorkerHostFactoryClientPlatformSupport>
      platform;

  NavigateTo(KURL("https://example.test/"),
             {{"Content-Security-Policy", "worker-src 'none'"}});

  const int initial_proxy_count = ThreadedMessagingProxyBase::ProxyCount();
  Persistent<CountingEventListener> counter =
      MakeGarbageCollected<CountingEventListener>();
  WeakPersistent<DedicatedWorker> weak_worker;
  {
    DummyExceptionStateForTesting exception_state;
    DedicatedWorker* worker =
        CreateWorker("https://example.test/worker.js", exception_state);
    ASSERT_FALSE(exception_state.HadException());
    ASSERT_TRUE(worker);
    worker->addEventListener(event_type_names::kError, counter.Get());
    weak_worker = worker;
  }

  // GC before the posted error task runs must not collect the worker before
  // its error listener fires.
  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_TRUE(weak_worker);

  test::RunPendingTasks();
  EXPECT_EQ(counter->count(), 1);

  // After the error event is dispatched, neither the DedicatedWorker nor its
  // messaging proxy should leak until ContextDestroyed().
  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_FALSE(weak_worker);
  EXPECT_EQ(ThreadedMessagingProxyBase::ProxyCount(), initial_proxy_count);
}

TEST_F(DedicatedWorkerEarlyAbortTest,
       CSPBlockedTerminatedBeforeErrorTaskSuppressesErrorAndDoesNotLeak) {
  ScopedTestingPlatformSupport<
      FakeWebDedicatedWorkerHostFactoryClientPlatformSupport>
      platform;

  NavigateTo(KURL("https://example.test/"),
             {{"Content-Security-Policy", "worker-src 'none'"}});

  const int initial_proxy_count = ThreadedMessagingProxyBase::ProxyCount();
  Persistent<CountingEventListener> counter =
      MakeGarbageCollected<CountingEventListener>();
  WeakPersistent<DedicatedWorker> weak_worker;
  {
    DummyExceptionStateForTesting exception_state;
    DedicatedWorker* worker =
        CreateWorker("https://example.test/worker.js", exception_state);
    ASSERT_FALSE(exception_state.HadException());
    ASSERT_TRUE(worker);
    worker->addEventListener(event_type_names::kError, counter.Get());
    worker->terminate();
    weak_worker = worker;
  }

  test::RunPendingTasks();
  EXPECT_EQ(counter->count(), 0);

  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_FALSE(weak_worker);
  EXPECT_EQ(ThreadedMessagingProxyBase::ProxyCount(), initial_proxy_count);
}

TEST_F(DedicatedWorkerEarlyAbortTest,
       OnScriptLoadStartFailedTerminatesProxyAndDoesNotLeak) {
  ScopedTestingPlatformSupport<
      FakeWebDedicatedWorkerHostFactoryClientPlatformSupport>
      platform;

  const int initial_proxy_count = ThreadedMessagingProxyBase::ProxyCount();
  Persistent<CountingEventListener> counter =
      MakeGarbageCollected<CountingEventListener>();
  WeakPersistent<DedicatedWorker> weak_worker;
  {
    DummyExceptionStateForTesting exception_state;
    DedicatedWorker* worker =
        CreateWorker("https://example.test/worker.js", exception_state);
    ASSERT_FALSE(exception_state.HadException());
    ASSERT_TRUE(worker);
    worker->addEventListener(event_type_names::kError, counter.Get());
    worker->OnScriptLoadStartFailed();
    EXPECT_EQ(counter->count(), 1);
    EXPECT_FALSE(worker->HasPendingActivity());
    weak_worker = worker;
  }

  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_FALSE(weak_worker);
  EXPECT_EQ(ThreadedMessagingProxyBase::ProxyCount(), initial_proxy_count);
}

namespace {

constexpr char kErrorEventMessage[] = "Uncaught Error: exception message";
constexpr char kErrorEventUrl[] = "http://another.origin/script.js";
constexpr unsigned kErrorEventLine = 7;
constexpr unsigned kErrorEventColumn = 13;

// Collects "error" events fired at a target and runs the given closure once
// the expected number of events has been observed.
class ErrorEventCollector final : public NativeEventListener {
 public:
  ErrorEventCollector(wtf_size_t expected_event_count,
                      base::OnceClosure quit_closure,
                      bool prevent_default = true)
      : expected_event_count_(expected_event_count),
        quit_closure_(std::move(quit_closure)),
        prevent_default_(prevent_default) {}

  void Invoke(ExecutionContext*, Event* event) override {
    auto* error_event = To<ErrorEvent>(event);
    if (prevent_default_) {
      error_event->preventDefault();
    }
    events_.push_back(error_event);
    if (events_.size() == expected_event_count_) {
      std::move(quit_closure_).Run();
    }
  }

  const HeapVector<Member<ErrorEvent>>& Events() const { return events_; }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(events_);
    NativeEventListener::Trace(visitor);
  }

 private:
  const wtf_size_t expected_event_count_;
  base::OnceClosure quit_closure_;
  const bool prevent_default_;
  HeapVector<Member<ErrorEvent>> events_;
};

ErrorEvent* CreateErrorEventWithLocation(ScriptState* script_state) {
  auto* location = MakeGarbageCollected<SourceLocation>(
      kErrorEventUrl, String(), kErrorEventLine, kErrorEventColumn, nullptr);
  return ErrorEvent::Create(kErrorEventMessage, location,
                            &script_state->World());
}

void DispatchErrorEventOnWorkerGlobalScope(
    SanitizeScriptErrors sanitize_script_errors,
    ExecutionContext* execution_context) {
  auto* global_scope = To<WorkerGlobalScope>(execution_context);
  ScriptState* script_state =
      global_scope->ScriptController()->GetScriptState();
  ScriptState::Scope scope(script_state);
  global_scope->DispatchErrorEvent(CreateErrorEventWithLocation(script_state),
                                   sanitize_script_errors);
}

// Dispatches a second error event on the worker global scope while the first
// one is being dispatched, so that the second event goes through the pending
// exception queue.
class DispatchNestedErrorEventListener final : public NativeEventListener {
 public:
  void Invoke(ExecutionContext* execution_context, Event*) override {
    DispatchErrorEventOnWorkerGlobalScope(SanitizeScriptErrors::kSanitize,
                                          execution_context);
  }
};

void DispatchNestedErrorEventOnWorkerGlobalScope(
    ExecutionContext* execution_context) {
  auto* global_scope = To<WorkerGlobalScope>(execution_context);
  global_scope->addEventListener(
      event_type_names::kError,
      MakeGarbageCollected<DispatchNestedErrorEventListener>());
  DispatchErrorEventOnWorkerGlobalScope(SanitizeScriptErrors::kDoNotSanitize,
                                        execution_context);
}

void ExpectSanitizedErrorEvent(const ErrorEvent* event,
                               ScriptState* script_state) {
  ScriptState::Scope scope(script_state);
  EXPECT_EQ(event->message(), "Script error.");
  EXPECT_TRUE(event->filename().empty());
  EXPECT_EQ(event->lineno(), 0u);
  EXPECT_EQ(event->colno(), 0u);
  EXPECT_TRUE(event->error(script_state).IsNull());
}

void ExpectUnsanitizedErrorEvent(const ErrorEvent* event) {
  EXPECT_EQ(event->message(), kErrorEventMessage);
  EXPECT_EQ(event->filename(), kErrorEventUrl);
  EXPECT_EQ(event->lineno(), kErrorEventLine);
  EXPECT_EQ(event->colno(), kErrorEventColumn);
}

}  // namespace

TEST_F(DedicatedWorkerTest, ErrorEventFromMutedScriptSanitizedOnWorkerObject) {
  // Script must run for the worker global scope to dispatch events.
  StartWorker();
  WaitUntilWorkerIsRunning();

  base::RunLoop run_loop;
  auto* collector =
      MakeGarbageCollected<ErrorEventCollector>(1u, run_loop.QuitClosure());
  WorkerObject()->addEventListener(event_type_names::kError, collector);

  RunOnWorkerThread(CrossThreadBindOnce(&DispatchErrorEventOnWorkerGlobalScope,
                                        SanitizeScriptErrors::kSanitize));
  run_loop.Run();

  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  const auto& events = collector->Events();
  ASSERT_EQ(events.size(), 1u);
  ExpectSanitizedErrorEvent(events[0], script_state);
}

TEST_F(DedicatedWorkerTest,
       ErrorEventFromMutedScriptPropagatesSanitizedToParentWindow) {
  StartWorker();
  WaitUntilWorkerIsRunning();

  base::RunLoop run_loop;
  auto* worker_collector = MakeGarbageCollected<ErrorEventCollector>(
      1u, base::DoNothing(), /*prevent_default=*/false);
  WorkerObject()->addEventListener(event_type_names::kError, worker_collector);

  auto* window_collector =
      MakeGarbageCollected<ErrorEventCollector>(1u, run_loop.QuitClosure());
  GetFrame().DomWindow()->addEventListener(event_type_names::kError,
                                           window_collector);

  RunOnWorkerThread(CrossThreadBindOnce(&DispatchErrorEventOnWorkerGlobalScope,
                                        SanitizeScriptErrors::kSanitize));
  run_loop.Run();

  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  const auto& worker_events = worker_collector->Events();
  ASSERT_EQ(worker_events.size(), 1u);
  ExpectSanitizedErrorEvent(worker_events[0], script_state);

  const auto& window_events = window_collector->Events();
  ASSERT_EQ(window_events.size(), 1u);
  ExpectSanitizedErrorEvent(window_events[0], script_state);
}

TEST_F(DedicatedWorkerTest,
       ErrorEventFromMutedScriptUnsanitizedWhenFeatureDisabled) {
  ScopedSanitizeWorkerErrorPropagationForTest scoped_feature(false);

  StartWorker();
  WaitUntilWorkerIsRunning();

  base::RunLoop run_loop;
  auto* collector =
      MakeGarbageCollected<ErrorEventCollector>(1u, run_loop.QuitClosure());
  WorkerObject()->addEventListener(event_type_names::kError, collector);

  RunOnWorkerThread(CrossThreadBindOnce(&DispatchErrorEventOnWorkerGlobalScope,
                                        SanitizeScriptErrors::kSanitize));
  run_loop.Run();

  const auto& events = collector->Events();
  ASSERT_EQ(events.size(), 1u);
  ExpectUnsanitizedErrorEvent(events[0]);
}

TEST_F(DedicatedWorkerTest, ErrorEventFromUnmutedScriptReportedToWorkerObject) {
  // Script must run for the worker global scope to dispatch events.
  StartWorker();
  WaitUntilWorkerIsRunning();

  base::RunLoop run_loop;
  auto* collector =
      MakeGarbageCollected<ErrorEventCollector>(1u, run_loop.QuitClosure());
  WorkerObject()->addEventListener(event_type_names::kError, collector);

  RunOnWorkerThread(CrossThreadBindOnce(&DispatchErrorEventOnWorkerGlobalScope,
                                        SanitizeScriptErrors::kDoNotSanitize));
  run_loop.Run();

  const auto& events = collector->Events();
  ASSERT_EQ(events.size(), 1u);
  ExpectUnsanitizedErrorEvent(events[0]);
}

TEST_F(DedicatedWorkerTest,
       NestedErrorEventFromMutedScriptSanitizedOnWorkerObject) {
  // Script must run for the worker global scope to dispatch events.
  StartWorker();
  WaitUntilWorkerIsRunning();

  base::RunLoop run_loop;
  auto* collector =
      MakeGarbageCollected<ErrorEventCollector>(2u, run_loop.QuitClosure());
  WorkerObject()->addEventListener(event_type_names::kError, collector);

  RunOnWorkerThread(
      CrossThreadBindOnce(&DispatchNestedErrorEventOnWorkerGlobalScope));
  run_loop.Run();

  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  const auto& events = collector->Events();
  ASSERT_EQ(events.size(), 2u);
  ExpectUnsanitizedErrorEvent(events[0]);
  ExpectSanitizedErrorEvent(events[1], script_state);
}

TEST_F(DedicatedWorkerTest,
       PendingErrorEventIdAdvancesPast32BitAndWrapsSafely) {
  StartWorker();
  WaitUntilWorkerIsRunning();

  auto flush_dom_manipulation_queue = [&]() {
    base::RunLoop worker_flush;
    PostCrossThreadTaskAndReply(
        *GetWorkerThread()->GetTaskRunner(TaskType::kDOMManipulation),
        FROM_HERE, CrossThreadBindOnce([]() {}),
        CrossThreadOnceClosure(worker_flush.QuitClosure()));
    worker_flush.Run();
    test::RunPendingTasks();
  };

  auto get_pending_count = [&]() {
    wtf_size_t count = 0;
    RunOnWorkerThread(CrossThreadBindOnce(
        [](wtf_size_t* out_count, ExecutionContext* execution_context) {
          *out_count = DedicatedWorkerTest::PendingErrorEventCount(
              To<DedicatedWorkerGlobalScope>(execution_context));
        },
        CrossThreadUnretained(&count)));
    return count;
  };

  // Phase 1: Dispatch and finish a normal error so `pending_error_events_`
  // contains a deleted bucket (tombstone) before testing boundary IDs.
  {
    base::RunLoop run_loop;
    auto* window_collector =
        MakeGarbageCollected<ErrorEventCollector>(1u, run_loop.QuitClosure());
    GetFrame().DomWindow()->addEventListener(event_type_names::kError,
                                             window_collector);
    RunOnWorkerThread(
        CrossThreadBindOnce(&DispatchErrorEventOnWorkerGlobalScope,
                            SanitizeScriptErrors::kDoNotSanitize));
    run_loop.Run();
    flush_dom_manipulation_queue();
    GetFrame().DomWindow()->removeEventListener(event_type_names::kError,
                                                window_collector,
                                                /*use_capture=*/false);
    EXPECT_EQ(get_pending_count(), 0u);
    ASSERT_EQ(GetPage().GetConsoleMessageStorage().size(), 1u);
    EXPECT_EQ(GetPage().GetConsoleMessageStorage().at(0)->Message(),
              kErrorEventMessage);
  }

  // Phase 2: Advance across the 32-bit unsigned boundary (0xFFFFFFFE ->
  // 0xFFFFFFFF -> 0x100000000) and verify entries survive full Oilpan GC
  // and complete round-trip delivery.
  {
    base::RunLoop run_loop;
    auto* window_collector =
        MakeGarbageCollected<ErrorEventCollector>(2u, run_loop.QuitClosure());
    GetFrame().DomWindow()->addEventListener(event_type_names::kError,
                                             window_collector);

    uint64_t first_id = 0;
    uint64_t second_id = 0;
    bool first_survived_gc = false;
    bool second_survived_gc = false;
    bool first_in_map = false;
    bool second_in_map = false;
    RunOnWorkerThread(CrossThreadBindOnce(
        [](uint64_t* out_first_id, uint64_t* out_second_id,
           bool* out_first_survived, bool* out_second_survived,
           bool* out_first_in_map, bool* out_second_in_map,
           ExecutionContext* execution_context) {
          auto* global_scope =
              To<DedicatedWorkerGlobalScope>(execution_context);
          constexpr uint64_t kSeed =
              static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()) - 1;
          DedicatedWorkerTest::SetLastPendingErrorEventId(global_scope, kSeed);

          WeakPersistent<ErrorEvent> weak1;
          WeakPersistent<ErrorEvent> weak2;
          {
            ScriptState* script_state =
                global_scope->ScriptController()->GetScriptState();
            ScriptState::Scope scope(script_state);

            ErrorEvent* event1 = CreateErrorEventWithLocation(script_state);
            weak1 = event1;
            global_scope->DispatchErrorEvent(
                event1, SanitizeScriptErrors::kDoNotSanitize);
            *out_first_id =
                DedicatedWorkerTest::GetLastPendingErrorEventId(global_scope);

            ErrorEvent* event2 = CreateErrorEventWithLocation(script_state);
            weak2 = event2;
            global_scope->DispatchErrorEvent(
                event2, SanitizeScriptErrors::kDoNotSanitize);
            *out_second_id =
                DedicatedWorkerTest::GetLastPendingErrorEventId(global_scope);
          }

          ThreadState::Current()->CollectAllGarbageForTesting();
          *out_first_survived = (weak1.Get() != nullptr);
          *out_second_survived = (weak2.Get() != nullptr);
          *out_first_in_map = DedicatedWorkerTest::HasPendingErrorEvent(
              global_scope, *out_first_id);
          *out_second_in_map = DedicatedWorkerTest::HasPendingErrorEvent(
              global_scope, *out_second_id);
        },
        CrossThreadUnretained(&first_id), CrossThreadUnretained(&second_id),
        CrossThreadUnretained(&first_survived_gc),
        CrossThreadUnretained(&second_survived_gc),
        CrossThreadUnretained(&first_in_map),
        CrossThreadUnretained(&second_in_map)));

    EXPECT_EQ(first_id,
              static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()));
    EXPECT_EQ(second_id,
              static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()) + 1);
    EXPECT_TRUE(
        (HeapHashMap<uint64_t, Member<ErrorEvent>>::IsValidKey(first_id)));
    EXPECT_TRUE(
        (HeapHashMap<uint64_t, Member<ErrorEvent>>::IsValidKey(second_id)));
    EXPECT_TRUE(first_survived_gc);
    EXPECT_TRUE(second_survived_gc);
    EXPECT_TRUE(first_in_map);
    EXPECT_TRUE(second_in_map);

    run_loop.Run();
    flush_dom_manipulation_queue();
    GetFrame().DomWindow()->removeEventListener(event_type_names::kError,
                                                window_collector,
                                                /*use_capture=*/false);
    EXPECT_EQ(get_pending_count(), 0u);
    EXPECT_EQ(GetPage().GetConsoleMessageStorage().size(), 3u);
  }

  // Phase 3: Wrap across the 64-bit boundary (UINT64_MAX - 1 -> wrap to 1,
  // skipping reserved keys UINT64_MAX and 0, and skipping active ID 1 to
  // assign 2), verifying Oilpan GC survival and normal round-trip delivery.
  {
    base::RunLoop run_loop;
    auto* window_collector =
        MakeGarbageCollected<ErrorEventCollector>(2u, run_loop.QuitClosure());
    GetFrame().DomWindow()->addEventListener(event_type_names::kError,
                                             window_collector);

    uint64_t active_id = 0;
    uint64_t wrapped_id = 0;
    bool active_survived_gc = false;
    bool wrapped_survived_gc = false;
    wtf_size_t pending_count_before_reply = 0;
    RunOnWorkerThread(CrossThreadBindOnce(
        [](uint64_t* out_active_id, uint64_t* out_wrapped_id,
           bool* out_active_survived, bool* out_wrapped_survived,
           wtf_size_t* out_pending_count, ExecutionContext* execution_context) {
          auto* global_scope =
              To<DedicatedWorkerGlobalScope>(execution_context);

          WeakPersistent<ErrorEvent> weak1;
          WeakPersistent<ErrorEvent> weak2;
          {
            ScriptState* script_state =
                global_scope->ScriptController()->GetScriptState();
            ScriptState::Scope scope(script_state);

            // Insert an active entry with ID 1.
            DedicatedWorkerTest::SetLastPendingErrorEventId(global_scope, 0);
            ErrorEvent* event1 = CreateErrorEventWithLocation(script_state);
            weak1 = event1;
            global_scope->DispatchErrorEvent(
                event1, SanitizeScriptErrors::kDoNotSanitize);
            *out_active_id =
                DedicatedWorkerTest::GetLastPendingErrorEventId(global_scope);

            // Advance to UINT64_MAX - 1; the next ID must skip UINT64_MAX, 0,
            // and the still-pending ID 1, landing on 2.
            DedicatedWorkerTest::SetLastPendingErrorEventId(
                global_scope, std::numeric_limits<uint64_t>::max() - 1);
            ErrorEvent* event2 = CreateErrorEventWithLocation(script_state);
            weak2 = event2;
            global_scope->DispatchErrorEvent(
                event2, SanitizeScriptErrors::kDoNotSanitize);
            *out_wrapped_id =
                DedicatedWorkerTest::GetLastPendingErrorEventId(global_scope);
          }

          ThreadState::Current()->CollectAllGarbageForTesting();
          *out_active_survived = (weak1.Get() != nullptr);
          *out_wrapped_survived = (weak2.Get() != nullptr);
          *out_pending_count =
              DedicatedWorkerTest::PendingErrorEventCount(global_scope);
        },
        CrossThreadUnretained(&active_id), CrossThreadUnretained(&wrapped_id),
        CrossThreadUnretained(&active_survived_gc),
        CrossThreadUnretained(&wrapped_survived_gc),
        CrossThreadUnretained(&pending_count_before_reply)));

    EXPECT_EQ(active_id, 1u);
    EXPECT_EQ(wrapped_id, 2u);
    EXPECT_TRUE(
        (HeapHashMap<uint64_t, Member<ErrorEvent>>::IsValidKey(active_id)));
    EXPECT_TRUE(
        (HeapHashMap<uint64_t, Member<ErrorEvent>>::IsValidKey(wrapped_id)));
    EXPECT_TRUE(active_survived_gc);
    EXPECT_TRUE(wrapped_survived_gc);
    EXPECT_EQ(pending_count_before_reply, 2u);

    run_loop.Run();
    flush_dom_manipulation_queue();
    GetFrame().DomWindow()->removeEventListener(event_type_names::kError,
                                                window_collector,
                                                /*use_capture=*/false);
    EXPECT_EQ(get_pending_count(), 0u);
    EXPECT_EQ(GetPage().GetConsoleMessageStorage().size(), 5u);
  }
}

TEST_F(DedicatedWorkerTest, CanceledErrorEventClearedFromPendingErrorEvents) {
  StartWorker();
  WaitUntilWorkerIsRunning();

  base::RunLoop run_loop;
  auto* collector = MakeGarbageCollected<ErrorEventCollector>(
      1u, run_loop.QuitClosure(), /*prevent_default=*/true);
  WorkerObject()->addEventListener(event_type_names::kError, collector);

  RunOnWorkerThread(CrossThreadBindOnce(&DispatchErrorEventOnWorkerGlobalScope,
                                        SanitizeScriptErrors::kDoNotSanitize));
  run_loop.Run();

  // Flush the worker's DOMManipulation queue so ProcessHandledException runs.
  base::RunLoop worker_flush;
  PostCrossThreadTaskAndReply(
      *GetWorkerThread()->GetTaskRunner(TaskType::kDOMManipulation), FROM_HERE,
      CrossThreadBindOnce([]() {}),
      CrossThreadOnceClosure(worker_flush.QuitClosure()));
  worker_flush.Run();
  test::RunPendingTasks();

  wtf_size_t pending_count = 1;
  RunOnWorkerThread(CrossThreadBindOnce(
      [](wtf_size_t* out_count, ExecutionContext* execution_context) {
        *out_count = DedicatedWorkerTest::PendingErrorEventCount(
            To<DedicatedWorkerGlobalScope>(execution_context));
      },
      CrossThreadUnretained(&pending_count)));

  EXPECT_EQ(collector->Events().size(), 1u);
  EXPECT_EQ(pending_count, 0u);
  EXPECT_EQ(GetPage().GetConsoleMessageStorage().size(), 0u);
}

TEST_F(DedicatedWorkerTest, MissingWorkerObjectClearsPendingErrorEvents) {
  StartWorker();
  WaitUntilWorkerIsRunning();

  WorkerMessagingProxy()->ClearWorkerObjectForTesting();

  RunOnWorkerThread(CrossThreadBindOnce(&DispatchErrorEventOnWorkerGlobalScope,
                                        SanitizeScriptErrors::kDoNotSanitize));
  // Run DedicatedWorkerMessagingProxy::DispatchErrorEvent on the parent thread.
  test::RunPendingTasks();

  // Flush the worker's DOMManipulation queue so ProcessHandledException runs.
  base::RunLoop worker_flush;
  PostCrossThreadTaskAndReply(
      *GetWorkerThread()->GetTaskRunner(TaskType::kDOMManipulation), FROM_HERE,
      CrossThreadBindOnce([]() {}),
      CrossThreadOnceClosure(worker_flush.QuitClosure()));
  worker_flush.Run();
  test::RunPendingTasks();

  wtf_size_t pending_count = 1;
  RunOnWorkerThread(CrossThreadBindOnce(
      [](wtf_size_t* out_count, ExecutionContext* execution_context) {
        *out_count = DedicatedWorkerTest::PendingErrorEventCount(
            To<DedicatedWorkerGlobalScope>(execution_context));
      },
      CrossThreadUnretained(&pending_count)));

  EXPECT_EQ(pending_count, 0u);
  EXPECT_EQ(GetPage().GetConsoleMessageStorage().size(), 0u);
}

namespace {

// Pauses the scheduler of `worker_thread` until its global scope is destroyed.
class ScopedWorkerSchedulerPause final
    : public GarbageCollected<ScopedWorkerSchedulerPause>,
      public ExecutionContextLifecycleObserver {
 public:
  explicit ScopedWorkerSchedulerPause(WorkerThread* worker_thread)
      : ExecutionContextLifecycleObserver(worker_thread->GlobalScope()),
        pause_handle_(worker_thread->GetScheduler()->Pause()) {}

  void ContextDestroyed() override { pause_handle_.reset(); }

 private:
  std::unique_ptr<scheduler::WorkerScheduler::PauseHandle> pause_handle_;
};

// Keeps objects on a worker's heap alive until the worker shuts down, without
// creating references to them from the main thread.
class WorkerHeapObjectRetainer final
    : public GarbageCollected<WorkerHeapObjectRetainer>,
      public Supplement<ExecutionContext> {
 public:
  static constexpr const char kSupplementName[] = "WorkerHeapObjectRetainer";

  static WorkerHeapObjectRetainer& From(ExecutionContext& context) {
    auto* retainer =
        Supplement<ExecutionContext>::From<WorkerHeapObjectRetainer>(context);
    if (!retainer) {
      retainer = MakeGarbageCollected<WorkerHeapObjectRetainer>(context);
      ProvideTo(context, retainer);
    }
    return *retainer;
  }

  explicit WorkerHeapObjectRetainer(ExecutionContext& context)
      : Supplement<ExecutionContext>(context) {}

  void Retain(DedicatedWorker* worker) { workers_.push_back(worker); }
  void Retain(ScopedWorkerSchedulerPause* pause) { pauses_.push_back(pause); }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(workers_);
    visitor->Trace(pauses_);
    Supplement<ExecutionContext>::Trace(visitor);
  }

 private:
  HeapVector<Member<DedicatedWorker>> workers_;
  HeapVector<Member<ScopedWorkerSchedulerPause>> pauses_;
};

// Starts a nested worker from `parent_context`, which must be a worker global
// scope. `did_terminate_event` is signaled when the nested worker thread has
// shut down, and `terminated_event` when the parent has been notified of that.
DedicatedWorker* StartNestedWorker(ExecutionContext* parent_context,
                                   base::WaitableEvent* did_terminate_event,
                                   base::WaitableEvent* terminated_event) {
  DedicatedWorkerMessagingProxyForTest* proxy = nullptr;
  auto* nested_worker = MakeGarbageCollected<DedicatedWorker>(
      parent_context, KURL("http://fake.url/nested.js"),
      WorkerOptions::Create(), [&](DedicatedWorker* worker) {
        proxy = MakeGarbageCollected<DedicatedWorkerMessagingProxyForTest>(
            parent_context, worker);
        return proxy;
      });
  nested_worker->UpdateStateIfNeeded();
  nested_worker->EmulateStartForTesting();
  proxy->SetWorkerThreadTerminatedEvent(terminated_event);
  proxy->GetDedicatedWorkerObjectProxy().SetDidTerminateWorkerThreadEvent(
      did_terminate_event);
  proxy->StartWorker(/*source_code=*/"");
  proxy->GetDedicatedWorkerObjectProxy().WaitUntilDidEvaluateTopLevelScript();
  WorkerHeapObjectRetainer::From(*parent_context).Retain(nested_worker);
  return nested_worker;
}

}  // namespace

// Regression test for https://crbug.com/570135707: a parent worker must finish
// shutting down when a nested worker terminates just after the parent was asked
// to terminate. The parent's shutdown task is queued first, so it shuts down
// the parent's task queues before the nested worker's termination notice gets
// to run there.
TEST_F(DedicatedWorkerTest, NestedWorkerTerminatesWhileParentShutsDown) {
  StartWorker();
  WaitUntilWorkerIsRunning();

  base::WaitableEvent nested_started;
  base::WaitableEvent parent_termination_requested;
  base::WaitableEvent nested_did_terminate;
  base::WaitableEvent nested_terminated;

  // Post directly instead of using `RunOnWorkerThread()`, which blocks the main
  // thread until the task finishes. This task waits for the main thread to
  // call `Terminate()`.
  PostCrossThreadTask(
      *GetWorkerThread()->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
      CrossThreadBindOnce(
          [](DedicatedWorkerThreadForTest* parent_thread,
             base::WaitableEvent* nested_started,
             base::WaitableEvent* parent_termination_requested,
             base::WaitableEvent* nested_did_terminate,
             base::WaitableEvent* nested_terminated) {
            DedicatedWorker* nested_worker =
                StartNestedWorker(parent_thread->GlobalScope(),
                                  nested_did_terminate, nested_terminated);
            nested_started->Signal();

            // Once the parent's shutdown task is queued behind this one,
            // terminate the nested worker and wait until it has posted its
            // termination notice to the parent.
            base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
            parent_termination_requested->Wait();
            nested_worker->terminate();
            nested_did_terminate->Wait();
          },
          CrossThreadUnretained(GetWorkerThread()),
          CrossThreadUnretained(&nested_started),
          CrossThreadUnretained(&parent_termination_requested),
          CrossThreadUnretained(&nested_did_terminate),
          CrossThreadUnretained(&nested_terminated)));

  {
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
    nested_started.Wait();
  }
  GetWorkerThread()->Terminate();
  parent_termination_requested.Signal();

  GetWorkerThread()->WaitForShutdownForTesting();
  EXPECT_TRUE(nested_terminated.IsSignaled());
  EXPECT_EQ(WorkerThread::ExitCode::kGracefullyTerminated,
            GetWorkerThread()->GetExitCodeForTesting());
}

// Regression test for https://crbug.com/570135707: if a nested worker
// terminates while its parent worker is paused, the parent must not be notified
// while it stays paused, but must still be notified (and finish shutting down)
// if it is terminated while paused.
TEST_F(DedicatedWorkerTest, NestedWorkerTerminatesWhileParentPaused) {
  StartWorker();
  WaitUntilWorkerIsRunning();

  base::WaitableEvent nested_did_terminate;
  base::WaitableEvent nested_terminated;

  RunOnWorkerThread(CrossThreadBindOnce(
      [](DedicatedWorkerThreadForTest* parent_thread,
         base::WaitableEvent* nested_did_terminate,
         base::WaitableEvent* nested_terminated,
         ExecutionContext* execution_context) {
        DedicatedWorker* nested_worker = StartNestedWorker(
            execution_context, nested_did_terminate, nested_terminated);
        WorkerHeapObjectRetainer::From(*execution_context)
            .Retain(MakeGarbageCollected<ScopedWorkerSchedulerPause>(
                parent_thread));
        nested_worker->terminate();
      },
      CrossThreadUnretained(GetWorkerThread()),
      CrossThreadUnretained(&nested_did_terminate),
      CrossThreadUnretained(&nested_terminated)));

  {
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
    nested_did_terminate.Wait();
  }

  // Round-trip an unpausable task through the parent, which would give the
  // termination notice a chance to run if it ignored the pause.
  RunOnWorkerThread(CrossThreadBindOnce([](ExecutionContext*) {}));
  EXPECT_FALSE(nested_terminated.IsSignaled());

  GetWorkerThread()->Terminate();
  GetWorkerThread()->WaitForShutdownForTesting();
  EXPECT_TRUE(nested_terminated.IsSignaled());
  EXPECT_EQ(WorkerThread::ExitCode::kGracefullyTerminated,
            GetWorkerThread()->GetExitCodeForTesting());
}

class DedicatedWorkerPermissionsPolicyTest : public PageTestBase {
 public:
  void SetUp() override {
    PageTestBase::SetUp();
    NavigateTo(KURL("https://example.com/"));
  }

  DedicatedWorker* CreateWorkerWithAllow(const String& url,
                                         const String& allow,
                                         ExceptionState& exception_state) {
    WorkerOptions* options = WorkerOptions::Create();
    if (!allow.IsNull()) {
      options->setAllow(allow);
    }
    return DedicatedWorker::Create(
        ToScriptStateForMainWorld(&GetFrame()),
        MakeGarbageCollected<V8UnionTrustedScriptURLOrUSVString>(url), options,
        exception_state);
  }

  std::unique_ptr<GlobalScopeCreationParams> CreateGlobalScopeCreationParams(
      DedicatedWorker* worker,
      const KURL& script_url,
      std::string_view permissions_policy_header = "",
      const KURL& final_response_url = KURL()) {
    net::HttpResponseHeaders::Builder builder(net::HttpVersion(1, 1), "200 OK");
    if (!permissions_policy_header.empty()) {
      builder.AddHeader("Permissions-Policy", permissions_policy_header);
    }
    scoped_refptr<net::HttpResponseHeaders> headers = builder.Build();
    return worker->CreateGlobalScopeCreationParams(
        script_url,
        final_response_url.IsNull() ? script_url : final_response_url,
        mojo::NullReceiver(), mojo::NullReceiver(), headers.get());
  }

  void StartWorker(DedicatedWorker* worker) { worker->Start(); }

  void DisableFeatureInCreator(
      network::mojom::PermissionsPolicyFeature feature) {
    network::ParsedPermissionsPolicy header_policy = {
        network::ParsedPermissionsPolicyDeclaration(feature)};
    GetFrame().DomWindow()->GetSecurityContext().SetPermissionsPolicy(
        network::PermissionsPolicy::CreateFromParentPolicy(
            /*parent_policy=*/nullptr, header_policy, /*container_policy=*/{},
            GetFrame().DomWindow()->GetSecurityOrigin()->ToUrlOrigin()));
    ASSERT_FALSE(GetFrame().DomWindow()->IsFeatureEnabled(feature));
  }

  const std::optional<network::ParsedPermissionsPolicy>& last_allow_parameter()
      const {
    return platform_->last_allow_parameter();
  }

 private:
  ScopedTestingPlatformSupport<
      FakeWebDedicatedWorkerHostFactoryClientPlatformSupport>
      platform_;
  ScopedPermissionsPolicyForDedicatedWorkersForTest scoped_feature_{true};
};

TEST_F(DedicatedWorkerPermissionsPolicyTest,
       SameOriginWorkerInheritsFeaturesByDefault) {
  DummyExceptionStateForTesting exception_state;
  KURL script_url("https://example.com/worker.js");
  DedicatedWorker* worker =
      CreateWorkerWithAllow(script_url.GetString(), String(), exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ASSERT_TRUE(worker);

  auto params = CreateGlobalScopeCreationParams(worker, script_url);
  ASSERT_TRUE(params->worker_permissions_policy);
  EXPECT_TRUE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kGeolocation));
  EXPECT_TRUE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kUsb));
  EXPECT_TRUE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kSerial));
}

TEST_F(DedicatedWorkerPermissionsPolicyTest,
       SameOriginWorkerCanRestrictFeaturesWithAllow) {
  DummyExceptionStateForTesting exception_state;
  KURL script_url("https://example.com/worker.js");
  DedicatedWorker* worker = CreateWorkerWithAllow(
      script_url.GetString(), "geolocation; serial 'none'", exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ASSERT_TRUE(worker);

  auto params = CreateGlobalScopeCreationParams(worker, script_url);
  ASSERT_TRUE(params->worker_permissions_policy);
  EXPECT_TRUE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kGeolocation));
  EXPECT_TRUE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kUsb));
  EXPECT_FALSE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kSerial));
}

TEST_F(DedicatedWorkerPermissionsPolicyTest,
       OpaqueOriginEmptyAllowOptionDisallowsAllDefaultSelfFeatures) {
  DummyExceptionStateForTesting exception_state;
  KURL data_url("data:text/javascript,");
  DedicatedWorker* worker =
      CreateWorkerWithAllow(data_url.GetString(), String(), exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ASSERT_TRUE(worker);

  worker->OnWorkerHostCreated(
      mojo::NullRemote(), mojo::NullRemote(),
      WebSecurityOrigin(SecurityOrigin::CreateUniqueOpaque()),
      base::UnguessableToken::Create());
  auto params = CreateGlobalScopeCreationParams(worker, data_url);
  ASSERT_TRUE(params->worker_permissions_policy);
  EXPECT_FALSE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kGeolocation));
  EXPECT_FALSE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kUsb));
}

TEST_F(DedicatedWorkerPermissionsPolicyTest,
       UnrecognizedFeatureLogsConsoleWarning) {
  DummyExceptionStateForTesting exception_state;
  DedicatedWorker* worker = CreateWorkerWithAllow(
      "https://example.com/worker.js", "unknown-feature", exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ASSERT_TRUE(worker);

  ASSERT_EQ(GetPage().GetConsoleMessageStorage().size(), 1u);
  EXPECT_EQ(GetPage().GetConsoleMessageStorage().at(0)->Message(),
            "Unrecognized feature: 'unknown-feature'.");
}

TEST_F(DedicatedWorkerPermissionsPolicyTest,
       DisallowedFeatureInCreatorFiresErrorEventAndLogsConsoleError) {
  // Disable geolocation in the creator frame's PermissionsPolicy.
  network::ParsedPermissionsPolicy header_policy = {
      network::ParsedPermissionsPolicyDeclaration(
          network::mojom::PermissionsPolicyFeature::kGeolocation)};
  GetFrame().DomWindow()->GetSecurityContext().SetPermissionsPolicy(
      network::PermissionsPolicy::CreateFromParentPolicy(
          /*parent_policy=*/nullptr, header_policy, /*container_policy=*/{},
          GetFrame().DomWindow()->GetSecurityOrigin()->ToUrlOrigin()));
  ASSERT_FALSE(GetFrame().DomWindow()->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kGeolocation));

  // Creating a worker without requesting 'geolocation' (or explicitly setting
  // "geolocation 'none'") should succeed even though geolocation is disabled in
  // the creator context.
  {
    DummyExceptionStateForTesting exception_state;
    DedicatedWorker* worker = CreateWorkerWithAllow(
        "https://example.com/worker.js", "geolocation 'none'", exception_state);
    ASSERT_FALSE(exception_state.HadException());
    ASSERT_TRUE(worker);
    auto* counter = MakeGarbageCollected<CountingEventListener>();
    worker->addEventListener(event_type_names::kError, counter);
    test::RunPendingTasks();
    EXPECT_EQ(counter->count(), 0);
    EXPECT_EQ(GetPage().GetConsoleMessageStorage().size(), 0u);
  }

  // Requesting 'geolocation' when it is disabled in the creator context logs a
  // console error naming the feature and dispatches an error event
  // asynchronously.
  {
    DummyExceptionStateForTesting exception_state;
    DedicatedWorker* worker = CreateWorkerWithAllow(
        "https://example.com/worker.js", "geolocation", exception_state);
    ASSERT_FALSE(exception_state.HadException());
    ASSERT_TRUE(worker);
    auto* counter = MakeGarbageCollected<CountingEventListener>();
    worker->addEventListener(event_type_names::kError, counter);

    ASSERT_EQ(GetPage().GetConsoleMessageStorage().size(), 1u);
    EXPECT_EQ(GetPage().GetConsoleMessageStorage().at(0)->Message(),
              "Permissions-Policy feature 'geolocation' specified in the "
              "'allow' option cannot be delegated by the creating context "
              "to the worker script's origin.");
    test::RunPendingTasks();
    EXPECT_EQ(counter->count(), 1);
  }
}

TEST_F(DedicatedWorkerPermissionsPolicyTest,
       AllowedFeaturesForOpaqueOriginWithDefaultPolicySucceed) {
  DummyExceptionStateForTesting exception_state;
  KURL data_url("data:text/javascript,");
  DedicatedWorker* worker = CreateWorkerWithAllow(
      data_url.GetString(), "geolocation; usb", exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ASSERT_TRUE(worker);

  worker->OnWorkerHostCreated(
      mojo::NullRemote(), mojo::NullRemote(),
      WebSecurityOrigin(SecurityOrigin::CreateUniqueOpaque()),
      base::UnguessableToken::Create());
  auto params = CreateGlobalScopeCreationParams(worker, data_url);
  ASSERT_TRUE(params->worker_permissions_policy);
  EXPECT_TRUE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kGeolocation));
  EXPECT_TRUE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kUsb));
  EXPECT_FALSE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kSerial));
}

TEST_F(DedicatedWorkerPermissionsPolicyTest,
       DisallowedFeatureForScriptOriginFiresErrorEventAndLogsConsoleError) {
  url::Origin creator_origin =
      GetFrame().DomWindow()->GetSecurityOrigin()->ToUrlOrigin();
  network::ParsedPermissionsPolicyDeclaration decl(
      network::mojom::PermissionsPolicyFeature::kGeolocation);
  decl.self_if_matches = creator_origin;
  network::ParsedPermissionsPolicy header_policy = {decl};
  GetFrame().DomWindow()->GetSecurityContext().SetPermissionsPolicy(
      network::PermissionsPolicy::CreateFromParentPolicy(
          /*parent_policy=*/nullptr, header_policy, /*container_policy=*/{},
          creator_origin));
  ASSERT_TRUE(GetFrame().DomWindow()->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kGeolocation));

  // Opaque-origin (data: URL) worker cannot be delegated 'geolocation' when
  // the creator declared `geolocation=(self)`.
  DummyExceptionStateForTesting exception_state;
  DedicatedWorker* worker = CreateWorkerWithAllow(
      "data:text/javascript,", "geolocation", exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ASSERT_TRUE(worker);
  auto* counter = MakeGarbageCollected<CountingEventListener>();
  worker->addEventListener(event_type_names::kError, counter);

  ASSERT_EQ(GetPage().GetConsoleMessageStorage().size(), 1u);
  EXPECT_EQ(GetPage().GetConsoleMessageStorage().at(0)->Message(),
            "Permissions-Policy feature 'geolocation' specified in the "
            "'allow' option cannot be delegated by the creating context "
            "to the worker script's origin.");
  test::RunPendingTasks();
  EXPECT_EQ(counter->count(), 1);
}

TEST_F(DedicatedWorkerPermissionsPolicyTest,
       DisallowedFeatureDoesNotFireSynchronousErrorEvent) {
  DisableFeatureInCreator(
      network::mojom::PermissionsPolicyFeature::kGeolocation);

  WorkerOptions* options = WorkerOptions::Create();
  options->setAllow("geolocation");
  DedicatedWorker* worker = MakeGarbageCollected<DedicatedWorker>(
      GetFrame().DomWindow(), KURL("https://example.com/worker.js"), options);
  worker->UpdateStateIfNeeded();

  auto* counter = MakeGarbageCollected<CountingEventListener>();
  worker->addEventListener(event_type_names::kError, counter);

  StartWorker(worker);
  // No error event should be dispatched synchronously during Start().
  EXPECT_EQ(counter->count(), 0);

  test::RunPendingTasks();
  EXPECT_EQ(counter->count(), 1);
  EXPECT_FALSE(worker->HasPendingActivity());
}

TEST_F(DedicatedWorkerPermissionsPolicyTest,
       DisallowedFeatureUnreferencedWorkerFiresErrorAndDoesNotLeak) {
  DisableFeatureInCreator(
      network::mojom::PermissionsPolicyFeature::kGeolocation);

  const int initial_proxy_count = ThreadedMessagingProxyBase::ProxyCount();
  Persistent<CountingEventListener> counter =
      MakeGarbageCollected<CountingEventListener>();
  WeakPersistent<DedicatedWorker> weak_worker;
  {
    DummyExceptionStateForTesting exception_state;
    DedicatedWorker* worker = CreateWorkerWithAllow(
        "https://example.com/worker.js", "geolocation", exception_state);
    ASSERT_FALSE(exception_state.HadException());
    ASSERT_TRUE(worker);
    worker->addEventListener(event_type_names::kError, counter.Get());
    weak_worker = worker;
  }

  // GC before the posted error task runs must not collect the worker before
  // its error listener fires.
  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_TRUE(weak_worker);

  test::RunPendingTasks();
  EXPECT_EQ(counter->count(), 1);

  // After the error event is dispatched, neither the DedicatedWorker nor its
  // messaging proxy should leak until ContextDestroyed().
  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_FALSE(weak_worker);
  EXPECT_EQ(ThreadedMessagingProxyBase::ProxyCount(), initial_proxy_count);
}

TEST_F(
    DedicatedWorkerPermissionsPolicyTest,
    DisallowedFeatureTerminatedBeforeErrorTaskSuppressesErrorAndDoesNotLeak) {
  DisableFeatureInCreator(
      network::mojom::PermissionsPolicyFeature::kGeolocation);

  const int initial_proxy_count = ThreadedMessagingProxyBase::ProxyCount();
  Persistent<CountingEventListener> counter =
      MakeGarbageCollected<CountingEventListener>();
  WeakPersistent<DedicatedWorker> weak_worker;
  {
    DummyExceptionStateForTesting exception_state;
    DedicatedWorker* worker = CreateWorkerWithAllow(
        "https://example.com/worker.js", "geolocation", exception_state);
    ASSERT_FALSE(exception_state.HadException());
    ASSERT_TRUE(worker);
    worker->addEventListener(event_type_names::kError, counter.Get());
    worker->terminate();
    weak_worker = worker;
  }

  test::RunPendingTasks();
  EXPECT_EQ(counter->count(), 0);

  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_FALSE(weak_worker);
  EXPECT_EQ(ThreadedMessagingProxyBase::ProxyCount(), initial_proxy_count);
}

TEST_F(DedicatedWorkerPermissionsPolicyTest,
       FeatureDisabledInheritsCreatorPermissionsPolicy) {
  ScopedPermissionsPolicyForDedicatedWorkersForTest scoped_feature(false);

  DummyExceptionStateForTesting exception_state;
  KURL script_url("https://example.com/worker.js");
  DedicatedWorker* worker = CreateWorkerWithAllow(
      script_url.GetString(), "geolocation 'none'", exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ASSERT_TRUE(worker);

  auto params = CreateGlobalScopeCreationParams(worker, script_url, "usb=()");
  ASSERT_TRUE(params->worker_permissions_policy);
  EXPECT_TRUE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kGeolocation));
  EXPECT_TRUE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kUsb));
}

TEST_F(DedicatedWorkerPermissionsPolicyTest, HeaderRestrictsDelegatedFeatures) {
  DummyExceptionStateForTesting exception_state;
  KURL script_url("https://example.com/worker.js");
  DedicatedWorker* worker =
      CreateWorkerWithAllow(script_url.GetString(), String(), exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ASSERT_TRUE(worker);

  auto params =
      CreateGlobalScopeCreationParams(worker, script_url, "serial=()");
  ASSERT_TRUE(params->worker_permissions_policy);
  EXPECT_TRUE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kGeolocation));
  EXPECT_TRUE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kUsb));
  EXPECT_FALSE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kSerial));
  EXPECT_EQ(GetPage().GetConsoleMessageStorage().size(), 0u);
}

TEST_F(DedicatedWorkerPermissionsPolicyTest,
       HeaderCannotEnableFeaturesThatWereNotDelegated) {
  DummyExceptionStateForTesting exception_state;
  KURL script_url("https://example.com/worker.js");
  DedicatedWorker* worker = CreateWorkerWithAllow(
      script_url.GetString(), "usb 'none'", exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ASSERT_TRUE(worker);

  auto params =
      CreateGlobalScopeCreationParams(worker, script_url, "usb=(self)");
  ASSERT_TRUE(params->worker_permissions_policy);
  EXPECT_TRUE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kSerial));
  EXPECT_FALSE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kUsb));
}

TEST_F(DedicatedWorkerPermissionsPolicyTest,
       HeaderUnrecognizedFeatureLogsWarning) {
  DummyExceptionStateForTesting exception_state;
  KURL script_url("https://example.com/worker.js");
  DedicatedWorker* worker =
      CreateWorkerWithAllow(script_url.GetString(), String(), exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ASSERT_TRUE(worker);

  auto params = CreateGlobalScopeCreationParams(
      worker, script_url, "serial=(), unknown-feature=()");
  ASSERT_TRUE(params->worker_permissions_policy);
  EXPECT_FALSE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kSerial));
  EXPECT_TRUE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kUsb));
  EXPECT_EQ(GetPage().GetConsoleMessageStorage().size(), 0u);
  ASSERT_EQ(params->permissions_policy_console_messages.size(), 1u);
  EXPECT_EQ(params->permissions_policy_console_messages[0].first,
            mojom::blink::ConsoleMessageLevel::kWarning);
  EXPECT_EQ(params->permissions_policy_console_messages[0].second,
            "Error with Permissions-Policy header: Unrecognized feature: "
            "'unknown-feature'.");
}

TEST_F(DedicatedWorkerPermissionsPolicyTest,
       InvalidHeaderLogsErrorAndIsIgnored) {
  DummyExceptionStateForTesting exception_state;
  KURL script_url("https://example.com/worker.js");
  DedicatedWorker* worker =
      CreateWorkerWithAllow(script_url.GetString(), String(), exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ASSERT_TRUE(worker);

  auto params = CreateGlobalScopeCreationParams(worker, script_url, "serial=(");
  ASSERT_TRUE(params->worker_permissions_policy);
  EXPECT_TRUE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kSerial));
  EXPECT_EQ(GetPage().GetConsoleMessageStorage().size(), 0u);
  ASSERT_EQ(params->permissions_policy_console_messages.size(), 1u);
  EXPECT_EQ(params->permissions_policy_console_messages[0].first,
            mojom::blink::ConsoleMessageLevel::kError);
  EXPECT_EQ(params->permissions_policy_console_messages[0].second,
            "Error with Permissions-Policy header: Parse of permissions policy "
            "failed because of errors reported by structured header parser.");
}

TEST_F(DedicatedWorkerPermissionsPolicyTest, LocalSchemeResponseIgnoresHeader) {
  DummyExceptionStateForTesting exception_state;
  KURL script_url("https://example.com/worker.js");
  KURL data_url("data:text/javascript,");
  DedicatedWorker* worker =
      CreateWorkerWithAllow(script_url.GetString(), String(), exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ASSERT_TRUE(worker);

  auto params = CreateGlobalScopeCreationParams(worker, script_url, "serial=()",
                                                data_url);
  ASSERT_TRUE(params->worker_permissions_policy);
  EXPECT_TRUE(params->worker_permissions_policy->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kSerial));
  EXPECT_TRUE(params->permissions_policy_console_messages.empty());
  EXPECT_EQ(GetPage().GetConsoleMessageStorage().size(), 0u);
}

TEST_F(DedicatedWorkerPermissionsPolicyTest,
       AllowParameterPassedToHostFactoryClient) {
  DummyExceptionStateForTesting exception_state;
  const KURL script_url("https://example.com/worker.js");
  const url::Origin origin =
      GetFrame().DomWindow()->GetSecurityOrigin()->ToUrlOrigin();

  // Without an `allow` option, an empty allow_parameter is passed.
  DedicatedWorker* default_worker =
      CreateWorkerWithAllow(script_url.GetString(), String(), exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ASSERT_TRUE(default_worker);
  ASSERT_TRUE(last_allow_parameter().has_value());
  EXPECT_TRUE(last_allow_parameter()->empty());

  // With an `allow` option, the parsed declarations are passed through.
  DedicatedWorker* restricted_worker = CreateWorkerWithAllow(
      script_url.GetString(), "geolocation; serial 'none'", exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ASSERT_TRUE(restricted_worker);
  ASSERT_TRUE(last_allow_parameter().has_value());
  ASSERT_EQ(last_allow_parameter()->size(), 2u);

  const auto& geo_decl = (*last_allow_parameter())[0];
  EXPECT_EQ(geo_decl.feature,
            network::mojom::PermissionsPolicyFeature::kGeolocation);
  EXPECT_TRUE(geo_decl.Contains(origin));

  const auto& serial_decl = (*last_allow_parameter())[1];
  EXPECT_EQ(serial_decl.feature,
            network::mojom::PermissionsPolicyFeature::kSerial);
  EXPECT_FALSE(serial_decl.Contains(origin));
}

TEST_F(DedicatedWorkerTest, PermissionsPolicyInWorkerGlobalScope) {
  ScopedTestingPlatformSupport<
      FakeWebDedicatedWorkerHostFactoryClientPlatformSupport>
      platform;
  ScopedPermissionsPolicyForDedicatedWorkersForTest scoped_feature(true);

  const KURL& script_url = WorkerMessagingProxy()->script_url();
  scoped_refptr<SecurityOrigin> security_origin =
      SecurityOrigin::Create(script_url);
  GetFrame().DomWindow()->GetSecurityContext().SetSecurityOriginForTesting(
      security_origin);
  GetFrame().DomWindow()->GetSecurityContext().SetPermissionsPolicy(
      network::PermissionsPolicy::CreateFromParentPolicy(
          /*parent_policy=*/nullptr, /*header_policy=*/{},
          /*container_policy=*/{}, security_origin->ToUrlOrigin()));

  DummyExceptionStateForTesting exception_state;
  WorkerOptions* options = WorkerOptions::Create();
  options->setAllow("usb 'none'");
  DedicatedWorker* worker = DedicatedWorker::Create(
      ToScriptStateForMainWorld(&GetFrame()),
      MakeGarbageCollected<V8UnionTrustedScriptURLOrUSVString>(
          script_url.GetString()),
      options, exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ASSERT_TRUE(worker);

  net::HttpResponseHeaders::Builder builder(net::HttpVersion(1, 1), "200 OK");
  builder.AddHeader("Permissions-Policy", "serial=(), unknown-feature=()");
  scoped_refptr<net::HttpResponseHeaders> headers = builder.Build();

  StartWorker("", worker->CreateGlobalScopeCreationParams(
                      script_url, script_url, mojo::NullReceiver(),
                      mojo::NullReceiver(), headers.get()));
  WaitUntilWorkerIsRunning();

  RunOnWorkerThread(
      CrossThreadBindOnce([](ExecutionContext* execution_context) {
        EXPECT_TRUE(execution_context->IsFeatureEnabled(
            network::mojom::PermissionsPolicyFeature::kGeolocation));
        EXPECT_FALSE(execution_context->IsFeatureEnabled(
            network::mojom::PermissionsPolicyFeature::kUsb));
        EXPECT_FALSE(execution_context->IsFeatureEnabled(
            network::mojom::PermissionsPolicyFeature::kSerial));

        auto* worker_global_scope = To<WorkerGlobalScope>(execution_context);
        ConsoleMessageStorage* console_messages =
            worker_global_scope->GetThread()->GetConsoleMessageStorage();
        ASSERT_EQ(console_messages->size(), 1u);
        EXPECT_EQ(console_messages->at(0)->GetSource(),
                  mojom::blink::ConsoleMessageSource::kSecurity);
        EXPECT_EQ(console_messages->at(0)->GetLevel(),
                  mojom::blink::ConsoleMessageLevel::kWarning);
        EXPECT_EQ(console_messages->at(0)->Message(),
                  "Error with Permissions-Policy header: Unrecognized feature: "
                  "'unknown-feature'.");
      }));
}

class DedicatedWorkerOpaqueOriginIsolationTest : public DedicatedWorkerTest {
 protected:
  void SetUp() override {
    Agent::ResetIsIsolatedContextForTest();
    Agent::SetIsIsolatedContext(true);
    DedicatedWorkerTest::SetUp();
  }

  void TearDown() override {
    DedicatedWorkerTest::TearDown();
    Agent::ResetIsIsolatedContextForTest();
  }

  void StartAndVerifyIsolationState(const KURL& script_url,
                                    scoped_refptr<SecurityOrigin> origin_to_use,
                                    bool csp_sandbox,
                                    bool expected_opaque,
                                    bool expected_isolated) {
    scoped_refptr<const SecurityOrigin> starter_origin =
        SecurityOrigin::Create(script_url);
    auto worker_settings =
        std::make_unique<WorkerSettings>(GetFrame().GetSettings());
    Vector<network::mojom::blink::ContentSecurityPolicyPtr> outside_csp;
    if (csp_sandbox) {
      auto csp = network::mojom::blink::ContentSecurityPolicy::New();
      csp->sandbox = network::mojom::blink::WebSandboxFlags::kAll;
      csp->header = network::mojom::blink::ContentSecurityPolicyHeader::New(
          "sandbox", network::mojom::ContentSecurityPolicyType::kEnforce,
          network::mojom::ContentSecurityPolicySource::kHTTP);
      outside_csp.push_back(std::move(csp));
    }
    auto params = std::make_unique<GlobalScopeCreationParams>(
        script_url, mojom::blink::ScriptType::kClassic,
        "fake global scope name", "fake user agent", UserAgentMetadata(),
        base::MakeRefCounted<EmptyWebWorkerFetchContext>(),
        std::move(outside_csp), mojo::NullRemote(),
        network::mojom::ReferrerPolicy::kDefault, starter_origin.get(),
        /*starter_secure_context=*/true, HttpsState::kModern,
        MakeGarbageCollected<WorkerClients>(), nullptr, nullptr,
        base::UnguessableToken::Create(), std::move(worker_settings),
        mojom::blink::V8CacheOptions::kDefault, nullptr, mojo::NullRemote(),
        mojo::NullRemote(), mojo::NullRemote(), BeginFrameProviderParams(),
        nullptr, base::UnguessableToken::Create(), ukm::kInvalidSourceId,
        GetFrame().DomWindow()->GetExecutionContextToken(),
        /*cross_origin_isolated_capability=*/false,
        /*parent_is_isolated_context=*/true, base::TimeTicks(),
        /*direct_sockets_force_enabled_in_parent=*/true, nullptr, nullptr,
        nullptr, net::StorageAccessApiStatus::kNone,
        /*require_cross_site_request_for_cookies=*/false,
        std::move(origin_to_use));

    WorkerMessagingProxy()->SetScriptURLForTesting(script_url);
    WorkerMessagingProxy()->StartWorker(/*source_code=*/"", std::move(params));
    WaitUntilWorkerIsRunning();

    RunOnWorkerThread(CrossThreadBindOnce(
        [](bool expected_opaque, bool expected_isolated,
           ExecutionContext* execution_context) {
          auto* global_scope =
              To<DedicatedWorkerGlobalScope>(execution_context);
          EXPECT_EQ(global_scope->GetSecurityOrigin()->IsOpaque(),
                    expected_opaque);
          EXPECT_EQ(global_scope->IsIsolatedContext(), expected_isolated);
          EXPECT_EQ(RuntimeEnabledFeatures::DirectSocketsEnabled(global_scope),
                    expected_isolated);
        },
        expected_opaque, expected_isolated));
  }
};

TEST_F(DedicatedWorkerOpaqueOriginIsolationTest,
       DataUrlWorkerClearsIsolatedContextAndDirectSockets) {
  StartAndVerifyIsolationState(KURL("data:text/javascript,"),
                               SecurityOrigin::CreateUniqueOpaque(),
                               /*csp_sandbox=*/false,
                               /*expected_opaque=*/true,
                               /*expected_isolated=*/false);
}

TEST_F(DedicatedWorkerOpaqueOriginIsolationTest,
       DataUrlWorkerWithNonOpaqueOriginClearsIsolatedContextAndDirectSockets) {
  const KURL data_url("data:text/javascript,");
  StartAndVerifyIsolationState(
      data_url, SecurityOrigin::Create(KURL("https://example.com/")),
      /*csp_sandbox=*/false,
      /*expected_opaque=*/false,
      /*expected_isolated=*/false);
}

TEST_F(DedicatedWorkerOpaqueOriginIsolationTest,
       NestedOpaqueOriginWorkerClearsIsolatedContextAndDirectSockets) {
  StartAndVerifyIsolationState(
      KURL("blob:null/de305d54-75b4-431b-adb2-eb6b9e546014"),
      /*origin_to_use=*/nullptr,
      /*csp_sandbox=*/false,
      /*expected_opaque=*/true,
      /*expected_isolated=*/false);
}

TEST_F(DedicatedWorkerOpaqueOriginIsolationTest,
       NonOpaqueIsolatedWorkerKeepsIsolatedContextAndDirectSockets) {
  StartAndVerifyIsolationState(KURL("https://example.com/worker.js"),
                               /*origin_to_use=*/nullptr,
                               /*csp_sandbox=*/false,
                               /*expected_opaque=*/false,
                               /*expected_isolated=*/true);
}

class DedicatedWorkerCspSandboxedOpaqueOriginTest
    : public DedicatedWorkerOpaqueOriginIsolationTest,
      public testing::WithParamInterface<bool> {
 protected:
  void SetUp() override {
    feature_list_.InitWithFeatureState(
        features::kCSPSandboxedWorkerOpaqueOrigin, GetParam());
    DedicatedWorkerOpaqueOriginIsolationTest::SetUp();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(DedicatedWorkerCspSandboxedOpaqueOriginTest,
       CspSandboxedWorkerClearsIsolatedContextAndDirectSockets) {
  const KURL blob_url(
      "blob:https://example.com/de305d54-75b4-431b-adb2-eb6b9e546014");
  StartAndVerifyIsolationState(blob_url,
                               GetParam() ? SecurityOrigin::Create(blob_url)
                                                ->DeriveNewOpaqueOrigin()
                                                ->IsolatedCopy()
                                          : nullptr,
                               /*csp_sandbox=*/true,
                               /*expected_opaque=*/true,
                               /*expected_isolated=*/false);
}

INSTANTIATE_TEST_SUITE_P(All,
                         DedicatedWorkerCspSandboxedOpaqueOriginTest,
                         testing::Bool());

TEST_F(DedicatedWorkerTest, EvaluateScriptBlockBeforeWorkerUrlInitialized) {
  ASSERT_TRUE(RuntimeEnabledFeatures::LongAnimationFrameWorkerEnabled());
  WorkerMessagingProxy()->StartWorkerWithoutEvaluatingScript();

  RunOnWorkerThread(CrossThreadBindOnce([](ExecutionContext* context) {
    auto* global_scope = To<DedicatedWorkerGlobalScope>(context);
    ASSERT_FALSE(global_scope->IsUrlValid());
    ASSERT_FALSE(global_scope->ScriptController()->IsReadyToEvaluate());
    ScriptState* script_state =
        global_scope->ScriptController()->GetScriptState();
    ASSERT_TRUE(script_state);
    ScriptState::Scope scope(script_state);
    // Regression test for AnimationFrameTimingMonitor receiving an empty
    // source URL before WorkerGlobalScope::Initialize() sets a valid URL.
    // Must not call WorkerGlobalScope::Url() and hit CHECK(url_.IsValid()).
    const KURL empty_url;
    probe::EvaluateScriptBlock probe_scope(*script_state, empty_url,
                                           /*is_module=*/false,
                                           /*sanitize=*/false);
  }));
}

TEST_F(DedicatedWorkerTest,
       InstallAdditionalCommandLineAPIBeforeWorkerInitialized) {
  ASSERT_TRUE(RuntimeEnabledFeatures::LongAnimationFrameWorkerEnabled());
  WorkerMessagingProxy()->StartWorkerWithoutEvaluatingScript();

  RunOnWorkerThread(CrossThreadBindOnce([](ExecutionContext* context) {
    auto* global_scope = To<DedicatedWorkerGlobalScope>(context);
    ASSERT_FALSE(global_scope->IsUrlValid());
    ASSERT_FALSE(global_scope->ScriptController()->IsReadyToEvaluate());
    ScriptState* script_state =
        global_scope->ScriptController()->GetScriptState();
    ASSERT_TRUE(script_state);
    ScriptState::Scope scope(script_state);

    v8::Isolate* isolate = global_scope->GetIsolate();
    v8::Local<v8::Context> v8_context = script_state->GetContext();
    v8::MicrotasksScope microtasks(v8_context,
                                   v8::MicrotasksScope::kDoNotRunMicrotasks);
    WorkerThreadDebugger* debugger = WorkerThreadDebugger::From(isolate);
    ASSERT_TRUE(debugger);

    // Regression test for DevTools installing the command-line API on a worker
    // immediately after contextCreated, before WorkerGlobalScope::Initialize()
    // sets a valid URL and calls PrepareForEvaluation(). Must not crash in
    // AnimationFrameTimingMonitor or V8ScriptRunner::CompileAndRunScript().
    v8::Local<v8::Object> command_line_api = v8::Object::New(isolate);
    static_cast<v8_inspector::V8InspectorClient*>(debugger)
        ->installAdditionalCommandLineAPI(v8_context, command_line_api);

    EXPECT_TRUE(command_line_api
                    ->Has(v8_context, V8String(isolate, "getEventListeners"))
                    .FromMaybe(false));
    EXPECT_FALSE(
        command_line_api->Has(v8_context, V8String(isolate, "monitorEvents"))
            .FromMaybe(true));
  }));
}

}  // namespace blink
