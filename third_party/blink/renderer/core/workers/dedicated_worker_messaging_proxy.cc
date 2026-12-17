// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/workers/dedicated_worker_messaging_proxy.h"

#include <memory>

#include "base/trace_event/typed_macros.h"
#include "services/network/public/mojom/fetch_api.mojom-blink.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/loader/javascript_framework_detection.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/v8_cache_options.mojom-blink.h"
#include "third_party/blink/public/mojom/worker/dedicated_worker_host.mojom-blink-forward.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/public/platform/web_policy_container.h"
#include "third_party/blink/renderer/bindings/core/v8/sanitize_script_errors.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_worker_options.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/events/error_event.h"
#include "third_party/blink/renderer/core/events/message_event.h"
#include "third_party/blink/renderer/core/fetch/request.h"
#include "third_party/blink/renderer/core/frame/csp/content_security_policy.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/inspector/inspector_trace_events.h"
#include "third_party/blink/renderer/core/inspector/thread_debugger_common_impl.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/loader/worker_resource_timing_notifier_impl.h"
#include "third_party/blink/renderer/core/messaging/blink_transferable_message.h"
#include "third_party/blink/renderer/core/script_type_names.h"
#include "third_party/blink/renderer/core/workers/dedicated_worker.h"
#include "third_party/blink/renderer/core/workers/dedicated_worker_object_proxy.h"
#include "third_party/blink/renderer/core/workers/dedicated_worker_thread.h"
#include "third_party/blink/renderer/core/workers/global_scope_creation_params.h"
#include "third_party/blink/renderer/core/workers/parent_execution_context_task_runners.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/wtf.h"
#include "third_party/perfetto/include/perfetto/tracing/track_event_args.h"

namespace blink {

DedicatedWorkerMessagingProxy::DedicatedWorkerMessagingProxy(
    ExecutionContext* execution_context,
    DedicatedWorker* worker_object)
    : DedicatedWorkerMessagingProxy(
          execution_context,
          worker_object,
          [](DedicatedWorkerMessagingProxy* messaging_proxy,
             DedicatedWorker* worker_object,
             ParentExecutionContextTaskRunners* runners) {
            return std::make_unique<DedicatedWorkerObjectProxy>(
                messaging_proxy, runners, worker_object->GetToken());
          }) {}

DedicatedWorkerMessagingProxy::DedicatedWorkerMessagingProxy(
    ExecutionContext* execution_context,
    DedicatedWorker* worker_object,
    base::FunctionRef<std::unique_ptr<DedicatedWorkerObjectProxy>(
        DedicatedWorkerMessagingProxy*,
        DedicatedWorker*,
        ParentExecutionContextTaskRunners*)> worker_object_proxy_factory)
    : ThreadedMessagingProxyBase(execution_context),
      worker_object_proxy_(
          worker_object_proxy_factory(this,
                                      worker_object,
                                      GetParentExecutionContextTaskRunners())),
      worker_object_(worker_object),
      virtual_time_pauser_(
          execution_context->GetScheduler()->CreateWebScopedVirtualTimePauser(
              "WorkerStart",
              WebScopedVirtualTimePauser::VirtualTaskDuration::kInstant)) {
  virtual_time_pauser_.PauseVirtualTime();
}

DedicatedWorkerMessagingProxy::~DedicatedWorkerMessagingProxy() = default;

void DedicatedWorkerMessagingProxy::StartWorkerGlobalScope(
    std::unique_ptr<GlobalScopeCreationParams> creation_params,
    std::unique_ptr<WorkerMainScriptLoadParameters>
        worker_main_script_load_params,
    const WorkerOptions* options,
    const KURL& script_url,
    const FetchClientSettingsObjectSnapshot& outside_settings_object,
    const v8_inspector::V8StackTraceId& stack_id,
    const DevToolsWorkerToken& devtools_worker_token,
    mojo::PendingRemote<mojom::blink::DedicatedWorkerHost>
        dedicated_worker_host,
    mojo::PendingRemote<mojom::blink::BackForwardCacheControllerHost>
        back_forward_cache_controller_host,
    std::unique_ptr<WebPolicyContainer> web_policy_container) {
  DCHECK(IsParentContextThread());
  if (AskedToTerminate()) {
    virtual_time_pauser_.UnpauseVirtualTime();
    // Worker.terminate() could be called from JS before the thread was
    // created.
    return;
  }

  // These must be stored before InitializeWorkerThread.
  pending_dedicated_worker_host_ = std::move(dedicated_worker_host);
  pending_back_forward_cache_controller_host_ =
      std::move(back_forward_cache_controller_host);
  bool initialized = InitializeWorkerThread(
      std::move(creation_params),
      CreateBackingThreadStartupData(GetExecutionContext()->GetIsolate()),
      devtools_worker_token.value());
  if (base::FeatureList::IsEnabled(
          blink::features::kWorkerThreadRespectTermRequest) &&
      !initialized) {
    virtual_time_pauser_.UnpauseVirtualTime();
    // if the current thread (i.e. parent thread) has been asked to terminate,
    // we do not start the child thread.
    return;
  }

  if (pending_freeze_is_in_back_forward_cache_.has_value()) {
    GetWorkerThread()->Freeze(*pending_freeze_is_in_back_forward_cache_);
    pending_freeze_is_in_back_forward_cache_.reset();
  }

  // Step 13: "Obtain script by switching on the value of options's type
  // member:"
  if (options->type() == V8WorkerType::Enum::kClassic) {
    // "classic: Fetch a classic worker script given url, outside settings,
    // destination, and inside settings."
    UseCounter::Count(GetExecutionContext(),
                      WebFeature::kClassicDedicatedWorker);
    auto* resource_timing_notifier =
        WorkerResourceTimingNotifierImpl::CreateForOutsideResourceFetcher(
            *GetExecutionContext());
    GetWorkerThread()->FetchAndRunClassicScript(
        script_url, std::move(worker_main_script_load_params),
        std::move(web_policy_container), outside_settings_object.CopyData(),
        resource_timing_notifier, stack_id);
  } else if (options->type() == V8WorkerType::Enum::kModule) {
    // "module: Fetch a module worker script graph given url, outside settings,
    // destination, the value of the credentials member of options, and inside
    // settings."
    UseCounter::Count(GetExecutionContext(),
                      WebFeature::kModuleDedicatedWorker);
    network::mojom::CredentialsMode credentials_mode =
        Request::V8RequestCredentialsToCredentialsMode(
            options->credentials().AsEnum());

    auto* resource_timing_notifier =
        WorkerResourceTimingNotifierImpl::CreateForOutsideResourceFetcher(
            *GetExecutionContext());
    GetWorkerThread()->FetchAndRunModuleScript(
        script_url, std::move(worker_main_script_load_params),
        std::move(web_policy_container), outside_settings_object.CopyData(),
        resource_timing_notifier, credentials_mode);
  } else {
    NOTREACHED();
  }
}

void DedicatedWorkerMessagingProxy::PostMessageToWorkerGlobalScope(
    BlinkTransferableMessage message) {
  DCHECK(IsParentContextThread());
  if (AskedToTerminate())
    return;
  if (!was_script_evaluated_) {
    queued_early_tasks_.push_back(TaskInfo{.message = std::move(message)});
    return;
  }
  PostCrossThreadTask(
      *GetWorkerThread()->GetTaskRunner(TaskType::kPostedMessage), FROM_HERE,
      CrossThreadBindOnce(
          &DedicatedWorkerObjectProxy::ProcessMessageFromWorkerObject,
          CrossThreadUnretained(&WorkerObjectProxy()), std::move(message),
          CrossThreadUnretained(GetWorkerThread())));
}

void DedicatedWorkerMessagingProxy::PostCustomEventToWorkerGlobalScope(
    TaskType task_type,
    CrossThreadFunction<Event*(ScriptState*, CustomEventMessage)>
        event_factory_callback,
    CrossThreadFunction<Event*(ScriptState* script_state)>
        event_factory_error_callback,
    CustomEventMessage message) {
  CHECK(IsParentContextThread());
  if (AskedToTerminate()) {
    return;
  }
  if (!was_script_evaluated_) {
    queued_early_tasks_.push_back(TaskInfo{
        .custom_event_info = CustomEventInfo{
            .task_type = task_type,
            .message = std::move(message),
            .event_factory_callback = std::move(event_factory_callback),
            .event_factory_error_callback =
                std::move(event_factory_error_callback)}});
    return;
  }
  PostCrossThreadTask(
      *GetWorkerThread()->GetTaskRunner(task_type), FROM_HERE,
      CrossThreadBindOnce(
          &DedicatedWorkerObjectProxy::ProcessCustomEventFromWorkerObject,
          CrossThreadUnretained(&WorkerObjectProxy()), std::move(message),
          CrossThreadUnretained(GetWorkerThread()),
          std::move(event_factory_callback),
          std::move(event_factory_error_callback)));
}

bool DedicatedWorkerMessagingProxy::HasPendingActivity() const {
  DCHECK(IsParentContextThread());
  return !AskedToTerminate();
}

void DedicatedWorkerMessagingProxy::DidFailToFetchScript() {
  DCHECK(IsParentContextThread());
  virtual_time_pauser_.UnpauseVirtualTime();
  if (!worker_object_ || AskedToTerminate())
    return;
  worker_object_->DispatchErrorEventForScriptFetchFailure();
}

void DedicatedWorkerMessagingProxy::Freeze(bool is_in_back_forward_cache) {
  DCHECK(IsParentContextThread());
  auto* worker_thread = GetWorkerThread();
  if (AskedToTerminate()) {
    return;
  }
  if (!worker_thread) {
    pending_freeze_is_in_back_forward_cache_ = is_in_back_forward_cache;
    return;
  }
  worker_thread->Freeze(is_in_back_forward_cache);
}

void DedicatedWorkerMessagingProxy::Unfreeze() {
  DCHECK(IsParentContextThread());
  auto* worker_thread = GetWorkerThread();
  if (AskedToTerminate()) {
    return;
  }
  if (!worker_thread) {
    pending_freeze_is_in_back_forward_cache_.reset();
    return;
  }
  worker_thread->Unfreeze();
}

void DedicatedWorkerMessagingProxy::DidEvaluateScript(
    bool success,
    const JavaScriptFrameworkDetectionResult& result) {
  DCHECK(IsParentContextThread());
  was_script_evaluated_ = true;

  virtual_time_pauser_.UnpauseVirtualTime();

  Vector<TaskInfo> tasks;
  queued_early_tasks_.swap(tasks);

  // The worker thread can already be terminated.
  if (!GetWorkerThread()) {
    DCHECK(AskedToTerminate());
    return;
  }

  // Report JS framework loads from the worker thread.
  if (success) {
    ExecutionContext* execution_context = GetExecutionContext();
    if (auto* window = DynamicTo<LocalDOMWindow>(execution_context)) {
      Document* document = window->document();
      if (document && document->Loader() &&
          document->Url().ProtocolIsInHttpFamily() &&
          document->BaseURL().ProtocolIsInHttpFamily()) {
        LocalFrame* const frame = document->GetFrame();
        if (frame && frame->IsOutermostMainFrame()) {
          document->Loader()->DidObserveJavaScriptFrameworks(result);
        }
      }
    }
  }

  // Post all queued tasks to the worker.
  // TODO(nhiroki): Consider whether to post the queued tasks to the worker when
  // |success| is false.
  for (auto& task : tasks) {
    if (task.message) {
      PostCrossThreadTask(
          *GetWorkerThread()->GetTaskRunner(TaskType::kPostedMessage),
          FROM_HERE,
          CrossThreadBindOnce(
              &DedicatedWorkerObjectProxy::ProcessMessageFromWorkerObject,
              CrossThreadUnretained(&WorkerObjectProxy()),
              std::move(*task.message),
              CrossThreadUnretained(GetWorkerThread())));
    } else {
      CHECK(task.custom_event_info);
      PostCrossThreadTask(
          *GetWorkerThread()->GetTaskRunner(task.custom_event_info->task_type),
          FROM_HERE,
          CrossThreadBindOnce(
              &DedicatedWorkerObjectProxy::ProcessCustomEventFromWorkerObject,
              CrossThreadUnretained(&WorkerObjectProxy()),
              std::move(task.custom_event_info->message),
              CrossThreadUnretained(GetWorkerThread()),
              std::move(task.custom_event_info->event_factory_callback),
              std::move(task.custom_event_info->event_factory_error_callback)));
    }
  }
}

void DedicatedWorkerMessagingProxy::PostMessageToWorkerObject(
    BlinkTransferableMessage message) {
  DCHECK(IsParentContextThread());
  if (!worker_object_ || AskedToTerminate())
    return;

  ThreadDebugger* debugger =
      ThreadDebugger::From(GetExecutionContext()->GetIsolate());
  GCedMessagePortArray* ports = MessagePort::EntanglePorts(
      *GetExecutionContext(), std::move(message.ports));
  debugger->ExternalAsyncTaskStarted(message.sender_stack_trace_id);
  if (message.message->CanDeserializeIn(GetExecutionContext())) {
    MessageEvent* event = MessageEvent::Create(
        ports, std::move(message.message), /* origin=*/nullptr,
        MessageEvent::kMessageIsSameOrigin,
        /* last_event_id=*/{}, /* source=*/nullptr);
    event->SetTraceId(message.trace_id);
    TRACE_EVENT(
        "devtools.timeline", "HandlePostMessage", "data",
        [&](perfetto::TracedValue context) {
          inspector_handle_post_message_event::Data(
              std::move(context), GetExecutionContext(), *event);
        },
        perfetto::Flow::Global(event->GetTraceId()));
    worker_object_->DispatchEvent(*event);
  } else {
    worker_object_->DispatchEvent(*MessageEvent::CreateError());
  }
  debugger->ExternalAsyncTaskFinished(message.sender_stack_trace_id);
}

void DedicatedWorkerMessagingProxy::DispatchErrorEvent(
    const String& error_message,
    const CrossThreadSourceLocation& cross_location,
    uint64_t exception_id,
    SanitizeScriptErrors sanitize_script_errors) {
  DCHECK(IsParentContextThread());
  auto notify_handled = [&]() {
    if (GetWorkerThread() && !AskedToTerminate()) {
      PostCrossThreadTask(
          *GetWorkerThread()->GetTaskRunner(TaskType::kDOMManipulation),
          FROM_HERE,
          CrossThreadBindOnce(
              &DedicatedWorkerObjectProxy::ProcessHandledException,
              CrossThreadUnretained(worker_object_proxy_.get()), exception_id,
              CrossThreadUnretained(GetWorkerThread())));
    }
  };
  if (!worker_object_) {
    notify_handled();
    return;
  }

  SourceLocation* location = cross_location.ToSourceLocation();

  // We don't bother checking the AskedToTerminate() flag for dispatching the
  // event on the owner context, because exceptions should *always* be reported
  // even if the thread is terminated as the spec says:
  //
  // "Thus, error reports propagate up to the chain of dedicated workers up to
  // the original Document, even if some of the workers along this chain have
  // been terminated and garbage collected."
  // https://html.spec.whatwg.org/C/#runtime-script-errors-2
  const SanitizeScriptErrors effective_sanitize =
      RuntimeEnabledFeatures::SanitizeWorkerErrorPropagationEnabled()
          ? sanitize_script_errors
          : SanitizeScriptErrors::kDoNotSanitize;

  ErrorEvent* event = ErrorEvent::Create(error_message, location, nullptr);
  ErrorEvent* event_for_worker_object =
      effective_sanitize == SanitizeScriptErrors::kSanitize
          ? ErrorEvent::CreateSanitizedError()
          : event;
  if (worker_object_->DispatchEvent(*event_for_worker_object) !=
      DispatchEventResult::kNotCanceled) {
    notify_handled();
    return;
  }

  // The worker thread can already be terminated.
  if (!GetWorkerThread()) {
    DCHECK(AskedToTerminate());
    return;
  }

  // The HTML spec requires to queue an error event using the DOM manipulation
  // task source.
  // https://html.spec.whatwg.org/C/#runtime-script-errors-2
  PostCrossThreadTask(
      *GetWorkerThread()->GetTaskRunner(TaskType::kDOMManipulation), FROM_HERE,
      CrossThreadBindOnce(
          &DedicatedWorkerObjectProxy::ProcessUnhandledException,
          CrossThreadUnretained(worker_object_proxy_.get()), exception_id,
          CrossThreadUnretained(GetWorkerThread())));

  // Propagate an unhandled error to the parent context.
  GetExecutionContext()->DispatchErrorEvent(event, effective_sanitize);
}

void DedicatedWorkerMessagingProxy::Trace(Visitor* visitor) const {
  visitor->Trace(worker_object_);
  ThreadedMessagingProxyBase::Trace(visitor);
}

std::optional<WorkerBackingThreadStartupData>
DedicatedWorkerMessagingProxy::CreateBackingThreadStartupData(
    v8::Isolate* isolate) {
  using HeapLimitMode = WorkerBackingThreadStartupData::HeapLimitMode;
  using AtomicsWaitMode = WorkerBackingThreadStartupData::AtomicsWaitMode;
  return WorkerBackingThreadStartupData(
      isolate->IsHeapLimitIncreasedForDebugging()
          ? HeapLimitMode::kIncreasedForDebugging
          : HeapLimitMode::kDefault,
      AtomicsWaitMode::kAllow);
}

std::unique_ptr<WorkerThread>
DedicatedWorkerMessagingProxy::CreateWorkerThread() {
  DCHECK(pending_dedicated_worker_host_);
  return std::make_unique<DedicatedWorkerThread>(
      GetExecutionContext(), WorkerObjectProxy(),
      std::move(pending_dedicated_worker_host_),
      std::move(pending_back_forward_cache_controller_host_));
}

}  // namespace blink
