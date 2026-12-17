// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/workers/dedicated_worker.h"

#include <optional>
#include <string>
#include <utility>

#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/task/single_thread_task_runner.h"
#include "base/trace_event/trace_id_helper.h"
#include "base/trace_event/typed_macros.h"
#include "base/unguessable_token.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy.h"
#include "services/network/public/mojom/fetch_api.mojom-blink.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/blink/public/common/blob/blob_utils.h"
#include "third_party/blink/public/mojom/browser_interface_broker.mojom-blink.h"
#include "third_party/blink/public/mojom/fetch/fetch_api_request.mojom-blink.h"
#include "third_party/blink/public/mojom/script/script_type.mojom-blink.h"
#include "third_party/blink/public/mojom/worker/dedicated_worker_host_factory.mojom-blink.h"
#include "third_party/blink/public/platform/web_content_settings_client.h"
#include "third_party/blink/public/platform/web_fetch_client_settings_object.h"
#include "third_party/blink/renderer/bindings/core/v8/serialization/post_message_helper.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_post_message_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_structured_serialize_options.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/event_target_names.h"
#include "third_party/blink/renderer/core/events/message_event.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/fetch/request.h"
#include "third_party/blink/renderer/core/fileapi/public_url_manager.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_client.h"
#include "third_party/blink/renderer/core/frame/web_frame_widget_impl.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/inspector/inspector_trace_events.h"
#include "third_party/blink/renderer/core/inspector/main_thread_debugger.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/loader/frame_loader.h"
#include "third_party/blink/renderer/core/loader/resource_initiator_helper.h"
#include "third_party/blink/renderer/core/loader/worker_fetch_context.h"
#include "third_party/blink/renderer/core/origin_trials/origin_trial_context.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/permissions_policy/permissions_policy_parser.h"
#include "third_party/blink/renderer/core/permissions_policy/policy_helper.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/core/script/script.h"
#include "third_party/blink/renderer/core/script_type_names.h"
#include "third_party/blink/renderer/core/workers/custom_event_message.h"
#include "third_party/blink/renderer/core/workers/dedicated_worker_messaging_proxy.h"
#include "third_party/blink/renderer/core/workers/global_scope_creation_params.h"
#include "third_party/blink/renderer/core/workers/outside_settings_csp_violation_reporter.h"
#include "third_party/blink/renderer/core/workers/worker_classic_script_loader.h"
#include "third_party/blink/renderer/core/workers/worker_clients.h"
#include "third_party/blink/renderer/core/workers/worker_global_scope.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/bindings/enumeration_base.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/graphics/begin_frame_provider.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher_properties.h"
#include "third_party/blink/renderer/platform/network/http_names.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/runtime_feature_state/runtime_feature_state_override_context.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/weborigin/security_policy.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "url/gurl.h"

namespace blink {

DedicatedWorker* DedicatedWorker::Create(
    ScriptState* script_state,
    const V8UnionTrustedScriptURLOrUSVString* url,
    const WorkerOptions* options,
    ExceptionState& exception_state) {
  ExecutionContext* context = ExecutionContext::From(script_state);
  DCHECK(context->IsContextThread());
  if (script_state->World().IsRestrictedIsolatedWorld()) {
    exception_state.ThrowSecurityError(
        "Worker creation is disabled in this isolated world.");
    return nullptr;
  }
  UseCounter::Count(context, WebFeature::kWorkerStart);
  if (context->IsContextDestroyed()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidAccessError,
                                      "The context provided is invalid.");
    return nullptr;
  }

  if (auto* window = DynamicTo<LocalDOMWindow>(context)) {
    if (window->GetFrame() && window->GetFrame()->Client() &&
        window->GetFrame()->Client()->AreDedicatedWorkersDisabled()) {
      exception_state.ThrowSecurityError(
          "Dedicated workers are not supported in this document.");
      return nullptr;
    }
  }

  String compliant_url = TrustedTypesCheckForScriptURL(
      url, context, trusted_types_names::kWorker,
      trusted_types_names::kConstructor, exception_state);
  if (exception_state.HadException()) {
    return nullptr;
  }

  KURL script_request_url = ResolveURL(context, compliant_url, exception_state);
  if (!script_request_url.IsValid()) {
    // Don't throw an exception here because it's already thrown in
    // ResolveURL().
    return nullptr;
  }

  if (context->IsWorkerGlobalScope()) {
    UseCounter::Count(context, WebFeature::kNestedDedicatedWorker);
  }

  DedicatedWorker* worker = MakeGarbageCollected<DedicatedWorker>(
      context, script_request_url, options);
  worker->UpdateStateIfNeeded();
  worker->Start();
  return worker;
}

DedicatedWorker::DedicatedWorker(ExecutionContext* context,
                                 const KURL& script_request_url,
                                 const WorkerOptions* options)
    : DedicatedWorker(
          context,
          script_request_url,
          options,
          [context](DedicatedWorker* worker) {
            return MakeGarbageCollected<DedicatedWorkerMessagingProxy>(context,
                                                                       worker);
          }) {}

DedicatedWorker::DedicatedWorker(
    ExecutionContext* context,
    const KURL& script_request_url,
    const WorkerOptions* options,
    base::FunctionRef<DedicatedWorkerMessagingProxy*(DedicatedWorker*)>
        context_proxy_factory)
    : AbstractWorker(context),
      ActiveScriptWrappable<DedicatedWorker>({}),
      script_request_url_(script_request_url),
      options_(options),
      context_proxy_(context_proxy_factory(this)),
      factory_client_(
          Platform::Current()->CreateDedicatedWorkerHostFactoryClient(
              this,
              GetExecutionContext()->GetBrowserInterfaceBroker())) {
  DCHECK(context->IsContextThread());
  DCHECK(script_request_url_.IsValid());
  DCHECK(context_proxy_);

  outside_fetch_client_settings_object_ =
      MakeGarbageCollected<FetchClientSettingsObjectSnapshot>(
          context->Fetcher()->GetProperties().GetFetchClientSettingsObject());
}

DedicatedWorker::~DedicatedWorker() = default;

void DedicatedWorker::Dispose() {
  DCHECK(!GetExecutionContext() || GetExecutionContext()->IsContextThread());
  context_proxy_->ParentObjectDestroyed();
  factory_client_.reset();
}

void DedicatedWorker::postMessage(ScriptState* script_state,
                                  const ScriptValue& message,
                                  HeapVector<ScriptObject> transfer,
                                  ExceptionState& exception_state) {
  PostMessageOptions* options = PostMessageOptions::Create();
  if (!transfer.empty()) {
    options->setTransfer(std::move(transfer));
  }
  postMessage(script_state, message, options, exception_state);
}

void DedicatedWorker::postMessage(ScriptState* script_state,
                                  const ScriptValue& message,
                                  const PostMessageOptions* options,
                                  ExceptionState& exception_state) {
  DCHECK(!GetExecutionContext() || GetExecutionContext()->IsContextThread());
  if (!GetExecutionContext()) {
    return;
  }

  BlinkTransferableMessage transferable_message;
  Transferables transferables;
  scoped_refptr<SerializedScriptValue> serialized_message =
      PostMessageHelper::SerializeMessageByMove(script_state->GetIsolate(),
                                                message, options, transferables,
                                                exception_state);
  if (exception_state.HadException()) {
    return;
  }
  DCHECK(serialized_message);
  transferable_message.message = serialized_message;

  // Disentangle the port in preparation for sending it to the remote context.
  transferable_message.ports = MessagePort::DisentanglePorts(
      ExecutionContext::From(script_state), transferables.message_ports,
      exception_state);
  if (exception_state.HadException()) {
    return;
  }

  // Serialization can run script that destroys this worker's context. If so,
  // drop the message, as on entry.
  if (!GetExecutionContext()) {
    return;
  }

  transferable_message.sender_origin =
      GetExecutionContext()->GetSecurityOrigin()->IsolatedCopy();
  transferable_message.user_activation =
      PostMessageHelper::CreateUserActivationSnapshot(GetExecutionContext(),
                                                      options);

  transferable_message.sender_stack_trace_id =
      ThreadDebugger::From(script_state->GetIsolate())
          ->StoreCurrentStackTrace("Worker.postMessage");
  uint64_t trace_id = base::trace_event::GetNextGlobalTraceId();
  transferable_message.trace_id = trace_id;
  context_proxy_->PostMessageToWorkerGlobalScope(
      std::move(transferable_message));
  TRACE_EVENT_INSTANT(
      "devtools.timeline", "SchedulePostMessage", "data",
      [&](perfetto::TracedValue context) {
        inspector_schedule_post_message_event::Data(
            std::move(context), GetExecutionContext(), trace_id);
      },
      perfetto::Flow::Global(trace_id));  // SchedulePostMessage
}

void DedicatedWorker::PostCustomEvent(
    TaskType task_type,
    ScriptState* script_state,
    CrossThreadFunction<Event*(ScriptState*, CustomEventMessage)>
        event_factory_callback,
    CrossThreadFunction<Event*(ScriptState*)> event_factory_error_callback,
    const ScriptValue& message,
    HeapVector<ScriptObject> transfer,
    ExceptionState& exception_state) {
  CHECK(!GetExecutionContext() || GetExecutionContext()->IsContextThread());
  if (!GetExecutionContext()) {
    return;
  }

  StructuredSerializeOptions* options = StructuredSerializeOptions::Create();
  if (!transfer.empty()) {
    options->setTransfer(std::move(transfer));
  }
  CustomEventMessage transferable_message;
  Transferables transferables;

  if (!message.IsEmpty()) {
    scoped_refptr<SerializedScriptValue> serialized_message =
        PostMessageHelper::SerializeMessageByMove(
            script_state->GetIsolate(), message, options, transferables,
            exception_state);
    if (exception_state.HadException()) {
      return;
    }
    CHECK(serialized_message);
    transferable_message.message = serialized_message;
  }
  // Disentangle the port in preparation for sending it to the remote context.
  transferable_message.ports = MessagePort::DisentanglePorts(
      ExecutionContext::From(script_state), transferables.message_ports,
      exception_state);
  if (exception_state.HadException()) {
    return;
  }

  transferable_message.sender_stack_trace_id =
      ThreadDebugger::From(script_state->GetIsolate())
          ->StoreCurrentStackTrace("Worker.PostCustomEvent");
  uint64_t trace_id = base::trace_event::GetNextGlobalTraceId();
  transferable_message.trace_id = trace_id;
  context_proxy_->PostCustomEventToWorkerGlobalScope(
      task_type, std::move(event_factory_callback),
      std::move(event_factory_error_callback), std::move(transferable_message));
  TRACE_EVENT_INSTANT(
      "devtools.timeline", "SchedulePostCustomEvent", "data",
      [&](perfetto::TracedValue context) {
        inspector_schedule_post_message_event::Data(
            std::move(context), GetExecutionContext(), trace_id);
      },
      perfetto::Flow::Global(trace_id));  // SchedulePostCustomEvent
}

// https://html.spec.whatwg.org/C/#worker-processing-model
void DedicatedWorker::Start() {
  TRACE_EVENT("blink.worker", "DedicatedWorker::Start");
  DCHECK(GetExecutionContext()->IsContextThread());

  if (!CheckCanReadScriptURLForNoThrow(script_request_url_) ||
      !CheckAllowedByCSPForNoThrow(script_request_url_)) {
    // Abort startup and asynchronously invoke OnScriptLoadStartFailed() so the
    // caller has a chance to register an error event handler before the error
    // event is dispatched and the proxy is terminated.
    GetExecutionContext()
        ->GetTaskRunner(TaskType::kInternalLoading)
        ->PostTask(FROM_HERE,
                   BindOnce(&DedicatedWorker::OnScriptLoadStartFailed,
                            WrapPersistent(this)));
    return;
  }

  if (RuntimeEnabledFeatures::PermissionsPolicyForDedicatedWorkersEnabled()) {
    std::optional<network::ParsedPermissionsPolicy> parsed_permissions_policy =
        ParsePermissionsPolicy(
            *ComputeWorkerOrigin(script_request_url_),
            options_->hasAllow() ? options_->allow() : g_empty_string);
    if (!parsed_permissions_policy) {
      factory_client_.reset();
      GetExecutionContext()
          ->GetTaskRunner(TaskType::kInternalLoading)
          ->PostTask(FROM_HERE,
                     BindOnce(&DedicatedWorker::OnScriptLoadStartFailed,
                              WrapPersistent(this)));
      return;
    }
    parsed_allow_parameter_ = std::move(parsed_permissions_policy).value();
  }

  start_time_ = base::TimeTicks::Now();

  // Capture the initiator URL and propagate it to DedicatedWorkerGlobalScope
  // via GlobalScopeCreationParams. Link to the initiator URL feature:
  // https://github.com/MicrosoftEdge/MSEdgeExplainers/blob/main/ResourceTimingInitiatorInfo/explainer.md
  if (RuntimeEnabledFeatures::ResourceTimingInitiatorEnabled()) {
    // Since we are starting a worker, JavaScript is running and initiating the
    // worker script resource.
    v8::Isolate* isolate = GetExecutionContext()->GetIsolate();
    worker_script_initiator_url_ =
        ResourceInitiatorHelper::GetScriptInitiatorUrl(*isolate);
  }

  // This needs to be done after the UpdateStateIfNeeded is called as
  // calling into the debugger can cause a breakpoint.
  v8_stack_trace_id_ = ThreadDebugger::From(GetExecutionContext()->GetIsolate())
                           ->StoreCurrentStackTrace("Worker Created");

  // For classic script, always use "same-origin" credentials mode.
  // https://html.spec.whatwg.org/C/#fetch-a-classic-worker-script
  // For module script, respect the credentials mode specified by
  // WorkerOptions.
  // https://html.spec.whatwg.org/C/#workeroptions
  auto credentials_mode = network::mojom::CredentialsMode::kSameOrigin;
  if (options_->type() == V8WorkerType::Enum::kModule) {
    credentials_mode = Request::V8RequestCredentialsToCredentialsMode(
        options_->credentials().AsEnum());
  }

  mojo::PendingRemote<mojom::blink::BlobURLToken> blob_url_token;
  if (script_request_url_.ProtocolIs("blob")) {
    GetExecutionContext()->GetPublicURLManager().ResolveAsBlobURLToken(
        script_request_url_, blob_url_token.InitWithNewPipeAndPassReceiver(),
        /*is_top_level_navigation=*/false);
  }

  if (script_request_url_.ProtocolIs("data")) {
    GetExecutionContext()->CountUse(WebFeature::kDataUrlDedicatedWorker);
  }

  factory_client_->CreateWorkerHost(
      token_, script_request_url_, credentials_mode,
      WebFetchClientSettingsObject(*outside_fetch_client_settings_object_),
      std::move(blob_url_token), parsed_allow_parameter_);
  // Continue in OnScriptLoadStarted() or OnScriptLoadStartFailed().
}

void DedicatedWorker::EmulateStartForTesting() {
  start_time_ = base::TimeTicks::Now();
}

void DedicatedWorker::terminate() {
  DCHECK(!GetExecutionContext() || GetExecutionContext()->IsContextThread());
  context_proxy_->TerminateGlobalScope();
}

void DedicatedWorker::ContextDestroyed() {
  DCHECK(GetExecutionContext()->IsContextThread());
  factory_client_.reset();
  terminate();
}

bool DedicatedWorker::HasPendingActivity() const {
  DCHECK(!GetExecutionContext() || GetExecutionContext()->IsContextThread());
  // The worker context does not exist while loading, so we must ensure that the
  // worker object is not collected, nor are its event listeners.
  return context_proxy_->HasPendingActivity();
}

void DedicatedWorker::OnWorkerHostCreated(
    CrossVariantMojoRemote<mojom::blink::BrowserInterfaceBrokerInterfaceBase>
        browser_interface_broker,
    CrossVariantMojoRemote<mojom::blink::DedicatedWorkerHostInterfaceBase>
        dedicated_worker_host,
    const WebSecurityOrigin& origin,
    const DevToolsWorkerToken& devtools_worker_token) {
  TRACE_EVENT("blink.worker", "DedicatedWorker::OnWorkerHostCreated");
  base::UmaHistogramTimes("Worker.TopLevelScript.WorkerHostCreatedTime",
                          base::TimeTicks::Now() - start_time_);
  DCHECK(!browser_interface_broker_);
  browser_interface_broker_ = std::move(browser_interface_broker);
  pending_dedicated_worker_host_ = std::move(dedicated_worker_host);
  origin_ = blink::SecurityOrigin::CreateFromUrlOrigin(url::Origin(origin));
  devtools_worker_token_ = devtools_worker_token;
}

void DedicatedWorker::OnScriptLoadStartFailed() {
  TRACE_EVENT("blink.worker", "DedicatedWorker::OnScriptLoadStartFailed");
  factory_client_.reset();
  context_proxy_->DidFailToFetchScript();
  context_proxy_->TerminateGlobalScope();
}

void DedicatedWorker::DispatchErrorEventForScriptFetchFailure() {
  DCHECK(!GetExecutionContext() || GetExecutionContext()->IsContextThread());
  // TODO(nhiroki): Add a console error message.
  DispatchEvent(*Event::CreateCancelable(event_type_names::kError));
}

std::unique_ptr<WebContentSettingsClient>
DedicatedWorker::CreateWebContentSettingsClient() {
  std::unique_ptr<WebContentSettingsClient> content_settings_client;
  if (auto* window = DynamicTo<LocalDOMWindow>(GetExecutionContext())) {
    return window->GetFrame()->Client()->CreateWorkerContentSettingsClient();
  } else if (GetExecutionContext()->IsWorkerGlobalScope()) {
    WebContentSettingsClient* web_worker_content_settings_client =
        To<WorkerGlobalScope>(GetExecutionContext())->ContentSettingsClient();
    if (web_worker_content_settings_client) {
      return web_worker_content_settings_client->Clone();
    }
  }
  return nullptr;
}

void DedicatedWorker::OnScriptLoadStarted(
    std::unique_ptr<WorkerMainScriptLoadParameters>
        worker_main_script_load_params,
    CrossVariantMojoRemote<
        mojom::blink::BackForwardCacheControllerHostInterfaceBase>
        back_forward_cache_controller_host,
    std::unique_ptr<WebPolicyContainer> policy_container,
    CrossVariantMojoReceiver<mojom::blink::ReportingObserverInterfaceBase>
        coep_reporting_observer,
    CrossVariantMojoReceiver<mojom::blink::ReportingObserverInterfaceBase>
        dip_reporting_observer,
    const std::optional<WebSecurityOrigin>& updated_origin) {
  UMA_HISTOGRAM_TIMES("Worker.TopLevelScript.LoadStartedTime",
                      base::TimeTicks::Now() - start_time_);
  TRACE_EVENT("blink.worker", "DedicatedWorker::OnScriptLoadStarted");
  if (updated_origin) {
    origin_ = blink::SecurityOrigin::CreateFromUrlOrigin(
        url::Origin(*updated_origin));
  }
  if (base::FeatureList::IsEnabled(
          features::kDedicatedWorkerAblationStudyEnabled)) {
    CHECK(GetExecutionContext());
    TRACE_EVENT("blink.worker", "DedicatedWorkerAblationStudyEnabled",
                "DedicatedWorkerStartDelayInMs",
                features::kDedicatedWorkerStartDelayInMs.Get());
    GetExecutionContext()
        ->GetTaskRunner(TaskType::kInternalDefault)
        ->PostDelayedTask(
            FROM_HERE,
            BindOnce(&DedicatedWorker::ContinueStartInternal,
                     WrapWeakPersistent(this), script_request_url_,
                     std::move(worker_main_script_load_params),
                     std::move(back_forward_cache_controller_host),
                     std::move(policy_container),
                     std::move(coep_reporting_observer),
                     std::move(dip_reporting_observer)),
            base::Milliseconds(features::kDedicatedWorkerStartDelayInMs.Get()));
    return;
  }
  ContinueStartInternal(
      script_request_url_, std::move(worker_main_script_load_params),
      std::move(back_forward_cache_controller_host),
      std::move(policy_container), std::move(coep_reporting_observer),
      std::move(dip_reporting_observer));
}

namespace {

// LINT.IfChange(DetermineFinalResponseUrl)
// Mirrors WorkerScriptFetcher::DetermineFinalResponseUrl() in content/browser.
GURL DetermineFinalResponseUrl(
    const GURL& initial_request_url,
    const WorkerMainScriptLoadParameters& main_script_load_params) {
  if (initial_request_url.SchemeIsLocal()) {
    return initial_request_url;
  }
  const network::mojom::URLResponseHead* url_response_head =
      main_script_load_params.response_head.get();
  if (!url_response_head->url_list_via_service_worker.empty()) {
    return url_response_head->url_list_via_service_worker.back();
  }
  if (!main_script_load_params.redirect_infos.empty()) {
    return main_script_load_params.redirect_infos.back().new_url;
  }
  return initial_request_url;
}
// LINT.ThenChange(//content/browser/worker_host/worker_script_fetcher.cc:DetermineFinalResponseUrl)

}  // namespace

void DedicatedWorker::ContinueStartInternal(
    const KURL& script_url,
    std::unique_ptr<WorkerMainScriptLoadParameters>
        worker_main_script_load_params,
    mojo::PendingRemote<mojom::blink::BackForwardCacheControllerHost>
        back_forward_cache_controller_host,
    std::unique_ptr<WebPolicyContainer> policy_container,
    mojo::PendingReceiver<mojom::blink::ReportingObserver>
        coep_reporting_observer,
    mojo::PendingReceiver<mojom::blink::ReportingObserver>
        dip_reporting_observer) {
  TRACE_EVENT("blink.worker", "DedicatedWorker::ContinueStartInternal");
  if (!GetExecutionContext()) {
    return;
  }
  CHECK(worker_main_script_load_params);
  CHECK(worker_main_script_load_params->response_head);
  // The browser process sends the DevTools token in OnWorkerHostCreated(),
  // before it sends OnScriptLoadStarted().
  CHECK(devtools_worker_token_);
  const GURL final_response_url = DetermineFinalResponseUrl(
      GURL(script_url), *worker_main_script_load_params);
  std::unique_ptr<GlobalScopeCreationParams> creation_params =
      CreateGlobalScopeCreationParams(
          script_url, KURL(final_response_url),
          std::move(coep_reporting_observer), std::move(dip_reporting_observer),
          worker_main_script_load_params->response_head->headers.get());
  context_proxy_->StartWorkerGlobalScope(
      std::move(creation_params), std::move(worker_main_script_load_params),
      options_, script_url, *outside_fetch_client_settings_object_,
      v8_stack_trace_id_, *devtools_worker_token_,
      std::move(pending_dedicated_worker_host_),
      std::move(back_forward_cache_controller_host),
      std::move(policy_container));
}

namespace {

BeginFrameProviderParams CreateBeginFrameProviderParams(
    ExecutionContext& execution_context) {
  DCHECK(execution_context.IsContextThread());
  // If we don't have a frame or we are not in window, some of the SinkIds
  // won't be initialized. If that's the case, the Worker will initialize it by
  // itself later.
  BeginFrameProviderParams begin_frame_provider_params;
  if (auto* window = DynamicTo<LocalDOMWindow>(execution_context)) {
    auto* web_local_frame = WebLocalFrameImpl::FromFrame(window->GetFrame());
    if (web_local_frame) {
      WebFrameWidgetImpl* widget = web_local_frame->LocalRootFrameWidget();
      begin_frame_provider_params.parent_frame_sink_id =
          widget->GetFrameSinkId();
    }
    begin_frame_provider_params.frame_sink_id =
        Platform::Current()->GenerateFrameSinkId();
  }
  return begin_frame_provider_params;
}

String GetHeader(const net::HttpResponseHeaders* response_headers,
                 const AtomicString& header_name) {
  if (!response_headers) {
    return g_empty_string;
  }
  std::optional<std::string> header =
      response_headers->GetNormalizedHeader(header_name.Utf8());
  return header ? String(*header) : g_empty_string;
}

}  // namespace

std::unique_ptr<GlobalScopeCreationParams>
DedicatedWorker::CreateGlobalScopeCreationParams(
    const KURL& script_url,
    const KURL& final_response_url,
    mojo::PendingReceiver<mojom::blink::ReportingObserver>
        coep_reporting_observer,
    mojo::PendingReceiver<mojom::blink::ReportingObserver>
        dip_reporting_observer,
    const net::HttpResponseHeaders* response_headers) {
  base::UnguessableToken parent_devtools_token;
  std::unique_ptr<WorkerSettings> settings;
  ExecutionContext* execution_context = GetExecutionContext();
  scoped_refptr<base::SingleThreadTaskRunner>
      agent_group_scheduler_compositor_task_runner;
  const SecurityOrigin* top_level_frame_security_origin;

  if (auto* window = DynamicTo<LocalDOMWindow>(execution_context)) {
    // When the main thread creates a new DedicatedWorker.
    auto* frame = window->GetFrame();
    parent_devtools_token = frame->GetDevToolsFrameToken();
    settings = std::make_unique<WorkerSettings>(frame->GetSettings());
    agent_group_scheduler_compositor_task_runner =
        execution_context->GetScheduler()
            ->ToFrameScheduler()
            ->GetAgentGroupScheduler()
            ->CompositorTaskRunner();
    top_level_frame_security_origin =
        window->GetFrame()->Top()->GetSecurityContext()->GetSecurityOrigin();
  } else {
    // When a DedicatedWorker creates another DedicatedWorker (nested worker).
    WorkerGlobalScope* worker_global_scope =
        To<WorkerGlobalScope>(execution_context);
    parent_devtools_token =
        worker_global_scope->GetThread()->GetDevToolsWorkerToken();
    settings = WorkerSettings::Copy(worker_global_scope->GetWorkerSettings());
    agent_group_scheduler_compositor_task_runner =
        worker_global_scope->GetAgentGroupSchedulerCompositorTaskRunner();
    top_level_frame_security_origin =
        worker_global_scope->top_level_frame_security_origin();
  }
  DCHECK(agent_group_scheduler_compositor_task_runner);
  DCHECK(top_level_frame_security_origin);

  mojom::blink::ScriptType script_type =
      (options_->type() == V8WorkerType::Enum::kClassic)
          ? mojom::blink::ScriptType::kClassic
          : mojom::blink::ScriptType::kModule;

  auto params = std::make_unique<GlobalScopeCreationParams>(
      script_url, script_type, options_->name(), execution_context->UserAgent(),
      execution_context->GetUserAgentMetadata(), CreateWebWorkerFetchContext(),
      mojo::Clone(
          execution_context->GetContentSecurityPolicy()->GetParsedPolicies()),
      OutsideSettingsCSPViolationReporter::BindNewRemote(*execution_context),
      network::mojom::ReferrerPolicy::kDefault,
      execution_context->GetSecurityOrigin(),
      execution_context->IsSecureContext(), execution_context->GetHttpsState(),
      MakeGarbageCollected<WorkerClients>(), CreateWebContentSettingsClient(),
      OriginTrialContext::GetInheritedTrialFeatures(execution_context).get(),
      parent_devtools_token, std::move(settings),
      mojom::blink::V8CacheOptions::kDefault,
      nullptr /* worklet_module_responses_map */,
      std::move(browser_interface_broker_),
      mojo::NullRemote() /* code_cache_host_interface */,
      mojo::NullRemote() /* blob_url_store */,
      CreateBeginFrameProviderParams(*execution_context),
      execution_context->GetSecurityContext().GetPermissionsPolicy(),
      execution_context->GetAgentClusterID(), execution_context->UkmSourceID(),
      execution_context->GetExecutionContextToken(),
      execution_context->CrossOriginIsolatedCapability(),
      execution_context->IsIsolatedContext(),
      /*time_origin=*/base::TimeTicks(),
      /*direct_sockets_force_enabled_in_parent=*/
      execution_context->GetRuntimeFeatureStateOverrideContext()
          ->IsDirectSocketsForceEnabled(),
      /*interface_registry=*/nullptr,
      std::move(agent_group_scheduler_compositor_task_runner),
      top_level_frame_security_origin,
      (origin_ && origin_->IsOpaque() &&
       base::FeatureList::IsEnabled(features::kCSPSandboxedWorkerOpaqueOrigin))
          ? net::StorageAccessApiStatus::kNone
          : execution_context->GetStorageAccessApiStatus(),
      /*require_cross_site_request_for_cookies=*/false,
      origin_ ? origin_->IsolatedCopy() : nullptr,
      std::move(coep_reporting_observer), std::move(dip_reporting_observer));
  params->dedicated_worker_start_time = start_time_;

  if (RuntimeEnabledFeatures::PermissionsPolicyForDedicatedWorkersEnabled()) {
    const SecurityOrigin* worker_origin =
        params->origin_to_use ? params->origin_to_use.get()
                              : execution_context->GetSecurityOrigin();
    const GURL final_response_gurl(final_response_url);
    network::ParsedPermissionsPolicy header_policy;
    if (!final_response_gurl.SchemeIsLocal()) {
      String permissions_policy_header =
          GetHeader(response_headers, http_names::kPermissionsPolicy);
      if (!permissions_policy_header.empty()) {
        PolicyParserMessageBuffer feature_policy_logger(
            "",
            /*discard_message=*/true);
        PolicyParserMessageBuffer permissions_policy_logger(
            "Error with Permissions-Policy header: ");
        // TODO(https://crbug.com/562705553): We actually need to pass the
        // worker's ExecutionContext to ParseHeader(), but for that we need to
        // move parsing to the worker thread.
        header_policy = PermissionsPolicyParser::ParseHeader(
            /*feature_policy_header=*/g_empty_string, permissions_policy_header,
            *worker_origin, feature_policy_logger, permissions_policy_logger);

        for (const auto& message : permissions_policy_logger.GetMessages()) {
          params->permissions_policy_console_messages.emplace_back(
              message.level, message.content);
        }
      }
    }

    params->worker_permissions_policy =
        network::PermissionsPolicy::CreateFromParentPolicy(
            execution_context->GetSecurityContext().GetPermissionsPolicy(),
            header_policy, parsed_allow_parameter_,
            worker_origin->ToUrlOrigin(),
            network::PermissionsPolicy::IsHeaderlessUrl(final_response_gurl));
    params->worker_permissions_policy_header = std::move(header_policy);
  }

  // Store the creator's document policy for inheritance by local-scheme
  // workers.
  const DocumentPolicy* creator_document_policy =
      execution_context->GetSecurityContext().GetDocumentPolicy();
  if (creator_document_policy) {
    params->creator_document_policy.policy =
        creator_document_policy->GetParsedPolicy();
  }
  // TODO(crbug.com/40786013): Inherit report-only Document-Policy once worker
  // global scopes support Document-Policy violation reporting.

  params->dedicated_worker_script_initiator_url = worker_script_initiator_url_;
  return params;
}

scoped_refptr<WebWorkerFetchContext>
DedicatedWorker::CreateWebWorkerFetchContext() {
  // This worker is being created by the window.
  if (auto* window = DynamicTo<LocalDOMWindow>(GetExecutionContext())) {
    scoped_refptr<WebWorkerFetchContext> web_worker_fetch_context;
    LocalFrame* frame = window->GetFrame();
    web_worker_fetch_context =
        frame->Client()->CreateWorkerFetchContext(factory_client_.get());
    web_worker_fetch_context->SetIsOnSubframe(!frame->IsOutermostMainFrame());
    return web_worker_fetch_context;
  }

  // This worker is being created by an existing worker (i.e., nested workers).
  // Clone the worker fetch context from the parent's one.
  auto* scope = To<WorkerGlobalScope>(GetExecutionContext());
  auto& worker_fetch_context =
      static_cast<WorkerFetchContext&>(scope->Fetcher()->Context());

  return factory_client_->CloneWorkerFetchContext(
      worker_fetch_context.GetWebWorkerFetchContext(),
      scope->GetTaskRunner(TaskType::kNetworking));
}

const AtomicString& DedicatedWorker::InterfaceName() const {
  return event_target_names::kWorker;
}

void DedicatedWorker::ContextLifecycleStateChanged(
    mojom::blink::FrameLifecycleState state) {
  ExecutionContext* execution_context = GetExecutionContext();
  DCHECK(execution_context->IsContextThread());
  // Nested workers receive Freeze()/Unfreeze() directly from their parent
  // WorkerThread so propagation does not wait for the parent worker thread to
  // run or race with asynchronous lifecycle notifications from the parent's
  // WorkerGlobalScope.
  if (execution_context->IsWorkerGlobalScope()) {
    return;
  }
  switch (state) {
    case mojom::blink::FrameLifecycleState::kPaused:
      // Do not do anything in this case. kPaused is only used
      // for when the main thread is paused we shouldn't worry
      // about pausing the worker thread in this case.
      break;
    case mojom::blink::FrameLifecycleState::kFrozen:
      if (!requested_frozen_) {
        requested_frozen_ = true;
        context_proxy_->Freeze(execution_context->is_in_back_forward_cache());
      }
      break;
    case mojom::blink::FrameLifecycleState::kRunning:
      if (requested_frozen_) {
        context_proxy_->Unfreeze();
        requested_frozen_ = false;
      }
      break;
  }
}

void DedicatedWorker::Trace(Visitor* visitor) const {
  visitor->Trace(options_);
  visitor->Trace(outside_fetch_client_settings_object_);
  visitor->Trace(context_proxy_);
  AbstractWorker::Trace(visitor);
}

}  // namespace blink
