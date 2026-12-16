// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/inspector/devtools_session.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/compiler_specific.h"
#include "base/containers/fixed_flat_set.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/trace_event/trace_event.h"
#include "third_party/blink/public/mojom/devtools/devtools_network_event.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/script_controller.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/inspector/devtools_agent.h"
#include "third_party/blink/renderer/core/inspector/inspected_frames.h"
#include "third_party/blink/renderer/core/inspector/inspector_base_agent.h"
#include "third_party/blink/renderer/core/inspector/inspector_injected_script_manager.h"
#include "third_party/blink/renderer/core/inspector/inspector_session_state.h"
#include "third_party/blink/renderer/core/inspector/inspector_task_runner.h"
#include "third_party/blink/renderer/core/inspector/protocol/protocol.h"
#include "third_party/blink/renderer/core/inspector/v8_inspector_string.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/platform/heap/cross_thread_handle.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/web_test_support.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/text/string_utf8_adaptor.h"
#include "third_party/inspector_protocol/crdtp/cbor.h"
#include "third_party/inspector_protocol/crdtp/dispatch.h"
#include "third_party/inspector_protocol/crdtp/json.h"
#include "third_party/perfetto/include/perfetto/tracing/track_event_args.h"

namespace blink {

namespace {
const char kV8StateKey[] = "v8";
const char kSessionId[] = "sessionId";

// Allow-list of Chrome DevTools Protocol methods that are safe to dispatch by
// interrupting V8 execution on the target thread.
//
// SECURITY NOTE: V8 interrupt callbacks run at stack check points (such as
// optimized loop back-edges) that JIT compilers model as having no JS heap
// writes. Only methods proven not to execute arbitrary page JavaScript (no
// getters, Proxy traps, Error.prepareStackTrace, toString/valueOf, or
// microtasks) may be listed here.
bool ShouldInterruptForMethod(std::string_view method) {
  static constexpr auto kInterruptMethods =
      base::MakeFixedFlatSet<std::string_view>({
          "Debugger.getPossibleBreakpoints",
          "Debugger.getScriptSource",
          "Debugger.getStackTrace",
          "Debugger.pause",
          "Debugger.removeBreakpoint",
          "Debugger.resume",
          "Debugger.setBreakpoint",
          "Debugger.setBreakpointByUrl",
          "Debugger.setBreakpointsActive",
          "Emulation.setScriptExecutionDisabled",
          "Page.crash",
          "Performance.getMetrics",
          "Runtime.terminateExecution",
      });
  return kInterruptMethods.contains(method);
}

std::vector<uint8_t> Get8BitStringFrom(v8_inspector::StringBuffer* msg) {
  const v8_inspector::StringView& s = msg->string();
  DCHECK(s.is8Bit());
  // SAFETY: `s.characters8()` valid for `s.length()` bytes.
  return std::vector<uint8_t>(s.characters8(),
                              UNSAFE_BUFFERS(s.characters8() + s.length()));
}

v8_inspector::V8EmbedderState ConvertEmbedderState(
    const mojom::blink::BrowserOriginatingSessionState* browser_state) {
  v8_inspector::V8EmbedderState embedder_state;
  if (!browser_state) {
    return embedder_state;
  }
  for (const auto& entry : browser_state->url_breakpoints) {
    v8_inspector::V8URLBreakpoint v8_bp;
    v8_bp.breakpointId = ToV8InspectorStringView(entry.key);
    v8_bp.lineNumber = entry.value->line_number;
    if (entry.value->column_number) {
      v8_bp.columnNumber = *entry.value->column_number;
    }
    if (entry.value->condition) {
      v8_bp.condition = ToV8InspectorStringView(entry.value->condition);
    }
    if (entry.value->locator->is_url()) {
      v8_bp.selectorType = v8_inspector::V8URLBreakpoint::kUrl;
      v8_bp.selector = ToV8InspectorStringView(entry.value->locator->get_url());
    } else if (entry.value->locator->is_url_regex()) {
      v8_bp.selectorType = v8_inspector::V8URLBreakpoint::kUrlRegex;
      v8_bp.selector =
          ToV8InspectorStringView(entry.value->locator->get_url_regex());
    } else if (entry.value->locator->is_script_hash()) {
      v8_bp.selectorType = v8_inspector::V8URLBreakpoint::kScriptHash;
      v8_bp.selector =
          ToV8InspectorStringView(entry.value->locator->get_script_hash());
    }
    embedder_state.urlBreakpoints.push_back(v8_bp);
  }
  return embedder_state;
}

// Tracks the outermost active DeferProtocolNotificationsScope on the current
// thread (or nullptr if none is active) so synchronous
// FlushProtocolNotifications() calls can register their session to be flushed
// once the outermost scope exits. Uses namespace-scope thread_local storage
// because DevTools sessions can run on the main thread or worker threads, so
// deferral state must be isolated per thread without heap allocation on the
// uncontended path.
constinit thread_local DevToolsSession::DeferProtocolNotificationsScope*
    g_outermost_defer_scope = nullptr;
}  // namespace

// Created and stored in unique_ptr on UI.
// Binds request, receives messages and destroys on IO.
class DevToolsSession::IOSession : public mojom::blink::DevToolsSession {
 public:
  IOSession(scoped_refptr<base::SingleThreadTaskRunner> io_task_runner,
            scoped_refptr<InspectorTaskRunner> inspector_task_runner,
            CrossThreadWeakHandle<::blink::DevToolsSession> session,
            mojo::PendingReceiver<mojom::blink::DevToolsSession> receiver)
      : io_task_runner_(io_task_runner),
        inspector_task_runner_(inspector_task_runner),
        session_(std::move(session)) {
    PostCrossThreadTask(
        *io_task_runner, FROM_HERE,
        CrossThreadBindOnce(&IOSession::BindInterface,
                            CrossThreadUnretained(this), std::move(receiver)));
  }

  IOSession(const IOSession&) = delete;
  IOSession& operator=(const IOSession&) = delete;

  ~IOSession() override = default;

  void BindInterface(
      mojo::PendingReceiver<mojom::blink::DevToolsSession> receiver) {
    receiver_.Bind(std::move(receiver), io_task_runner_);

    // We set the disconnect handler for the IO session to detach the devtools
    // session from its V8 session. This is necessary to unpause and detach
    // the main thread session if the main thread is blocked in
    // an instrumentation pause.
    receiver_.set_disconnect_handler(blink::BindOnce(
        [](scoped_refptr<InspectorTaskRunner> inspector_task_runner,
           CrossThreadWeakHandle<::blink::DevToolsSession> session) {
          inspector_task_runner->AppendTask(CrossThreadBindOnce(
              &::blink::DevToolsSession::DetachFromV8,
              MakeUnwrappingCrossThreadWeakHandle(session)));
        },
        inspector_task_runner_, session_));
  }

  void DeleteSoon() { io_task_runner_->DeleteSoon(FROM_HERE, this); }

  // mojom::blink::DevToolsSession implementation.
  void DispatchProtocolCommand(int call_id,
                               const String& method,
                               base::span<const uint8_t> message,
                               const String& fallthrough_data) override {
    TRACE_EVENT("devtools", "IOSession::DispatchProtocolCommand",
                perfetto::Flow::ProcessScoped(call_id), "call_id", call_id);
    // Crash renderer.
    if (method == "Page.crash") {
      NOTREACHED();
    }
    // Post a task to the worker or main renderer thread that will interrupt V8
    // and be run immediately. Only methods that do not run JS code are safe.
    Vector<uint8_t> message_copy;
    message_copy.append_range(message);
    if (ShouldInterruptForMethod(StringUtf8Adaptor(method).AsStringView())) {
      inspector_task_runner_->AppendTask(CrossThreadBindOnce(
          &::blink::DevToolsSession::DispatchProtocolCommandImpl,
          MakeUnwrappingCrossThreadWeakHandle(session_), call_id, method,
          std::move(message_copy), fallthrough_data));
    } else {
      inspector_task_runner_->AppendTaskDontInterrupt(CrossThreadBindOnce(
          &::blink::DevToolsSession::DispatchProtocolCommandImpl,
          MakeUnwrappingCrossThreadWeakHandle(session_), call_id, method,
          std::move(message_copy), fallthrough_data));
    }
  }

  void UnpauseAndTerminate() override {
    inspector_task_runner_->AppendTask(
        CrossThreadBindOnce(&::blink::DevToolsSession::UnpauseAndTerminate,
                            MakeUnwrappingCrossThreadWeakHandle(session_)));
  }

 private:
  scoped_refptr<base::SingleThreadTaskRunner> io_task_runner_;
  scoped_refptr<InspectorTaskRunner> inspector_task_runner_;
  CrossThreadWeakHandle<::blink::DevToolsSession> session_;
  mojo::Receiver<mojom::blink::DevToolsSession> receiver_{this};
};

DevToolsSession::DevToolsSession(
    DevToolsAgent* agent,
    mojo::PendingAssociatedRemote<mojom::blink::DevToolsSessionHost>
        host_remote,
    mojo::PendingAssociatedReceiver<mojom::blink::DevToolsSession>
        main_receiver,
    mojo::PendingReceiver<mojom::blink::DevToolsSession> io_receiver,
    mojom::blink::DevToolsSessionStatePtr reattach_session_state,
    bool client_expects_binary_responses,
    bool client_is_trusted,
    const String& session_id,
    bool session_waits_for_debugger,
    scoped_refptr<base::SequencedTaskRunner> mojo_task_runner)
    : agent_(agent),
      inspector_backend_dispatcher_(new protocol::UberDispatcher(this)),
      session_state_(std::move(reattach_session_state)),
      client_expects_binary_responses_(client_expects_binary_responses),
      client_is_trusted_(client_is_trusted),
      v8_session_state_(kV8StateKey),
      v8_session_state_cbor_(&v8_session_state_, /*default_value=*/{}),
      session_id_(session_id),
      session_waits_for_debugger_(session_waits_for_debugger),
      injected_script_manager_(
          MakeGarbageCollected<InspectorInjectedScriptManager>(
              agent_->inspected_frames_.Get())) {
  receiver_.Bind(std::move(main_receiver), mojo_task_runner);

  io_session_ =
      new IOSession(agent_->io_task_runner_, agent_->inspector_task_runner_,
                    MakeCrossThreadWeakHandle(this), std::move(io_receiver));

  host_remote_.Bind(std::move(host_remote), mojo_task_runner);
  host_remote_.set_disconnect_handler(
      BindOnce(&DevToolsSession::Detach, WrapWeakPersistent(this)));

  const auto* reattach_state = session_state_.ReattachState();
  if (reattach_state && reattach_state->browser_originating_session_state) {
    for (const auto& entry : reattach_state->browser_originating_session_state
                                 ->scripts_to_evaluate_on_new_document) {
      injected_script_manager_->AddScriptToEvaluateOnNewDocument(
          entry.key, entry.value.Clone(), false);
    }
    script_to_evaluate_on_load_ =
        reattach_state->browser_originating_session_state
            ->script_to_evaluate_on_load_once;
  }

  bool restore =
      reattach_state && reattach_state->renderer_originating_session_state;
  v8_session_state_.InitFrom(&session_state_);
  agent_->client_->AttachSession(this, restore);
  agent_->probe_sink_->AddDevToolsSession(this);
  if (restore) {
    for (wtf_size_t i = 0; i < agents_.size(); i++) {
      agents_[i]->Restore();
    }
  }
}

DevToolsSession::~DevToolsSession() {
  DCHECK(IsDetached());
}

void DevToolsSession::ConnectToV8(v8_inspector::V8Inspector* inspector,
                                  int context_group_id) {
  const auto& cbor = v8_session_state_cbor_.Get();
  const auto* reattach_state = session_state_.ReattachState();

  v8_session_ = V8SessionHolder(inspector->connectShared(
      context_group_id, this,
      v8_inspector::StringView(cbor.data(), cbor.size()),
      client_is_trusted_ ? v8_inspector::V8Inspector::kFullyTrusted
                         : v8_inspector::V8Inspector::kUntrusted,
      session_waits_for_debugger_
          ? v8_inspector::V8Inspector::kWaitingForDebugger
          : v8_inspector::V8Inspector::kNotWaitingForDebugger,
      ConvertEmbedderState(
          reattach_state
              ? reattach_state->browser_originating_session_state.get()
              : nullptr)));
  injected_script_manager_->SetV8Session(v8_session_.get());
}

bool DevToolsSession::IsDetached() {
  return !io_session_;
}

void DevToolsSession::Append(InspectorAgent* agent) {
  agents_.push_back(agent);
  agent->SetDevToolsSession(this);
  agent->Init(agent_->probe_sink_.Get(), inspector_backend_dispatcher_.get(),
              &session_state_, v8_session_);
}

void DevToolsSession::Detach() {
  agent_->client_->DebuggerTaskStarted();
  agent_->client_->DetachSession(this);
  agent_->DetachDevToolsSession(this);
  receiver_.reset();
  host_remote_.reset();
  CHECK(io_session_);
  io_session_->DeleteSoon();
  io_session_ = nullptr;
  agent_->probe_sink_->RemoveDevToolsSession(this);
  inspector_backend_dispatcher_.reset();
  for (wtf_size_t i = agents_.size(); i > 0; i--) {
    agents_[i - 1]->Dispose();
  }
  agents_.clear();
  injected_script_manager_->SetV8Session(nullptr);
  v8_session_->stop();
  v8_session_.reset();
  agent_->client_->DebuggerTaskFinished();
}

void DevToolsSession::DetachFromV8() {
  if (v8_session_) {
    v8_session_->stop();
  }
}

void DevToolsSession::DispatchProtocolCommand(int call_id,
                                              const String& method,
                                              base::span<const uint8_t> message,
                                              const String& fallthrough_data) {
  TRACE_EVENT("devtools", "DevToolsSession::DispatchProtocolCommand",
              perfetto::Flow::ProcessScoped(call_id), "call_id", call_id);
  return DispatchProtocolCommandImpl(call_id, method, message,
                                     fallthrough_data);
}

void DevToolsSession::DispatchProtocolCommandImpl(
    int call_id,
    const String& method,
    base::span<const uint8_t> data,
    const String& fallthrough_data) {
  DCHECK(crdtp::cbor::IsCBORMessage(
      crdtp::span<uint8_t>(data.data(), data.size())));
  TRACE_EVENT("devtools", "DevToolsSession::DispatchProtocolCommandImpl",
              perfetto::Flow::ProcessScoped(call_id), "call_id", call_id);
  TRACE_EVENT1("devtools", "api_call", "method_name", method);

  // IOSession does not provide ordering guarantees relative to
  // Session, so a command may come to IOSession after Session is detached,
  // and get posted to main thread to this method.
  //
  // At the same time, Session may not be garbage collected yet
  // (even though already detached), and CrossThreadWeakHandle<Session>
  // will still be valid.
  //
  // Both these factors combined may lead to this method being called after
  // detach, so we have to check it here.
  if (IsDetached()) {
    return;
  }
  // Apply any media-query settings invalidation deferred during an earlier V8
  // interrupt (e.g. `Emulation.setScriptExecutionDisabled`) before dispatching
  // a normal protocol command so CSS queries observe up-to-date `@media`
  // state regardless of task-queue scheduling.
  if (!agent_->IsInterruptingExecution() && agent_->inspected_frames_) {
    agent_->inspected_frames_->Root()
        ->GetPage()
        ->FlushDeferredMediaQuerySettingsChanged();
  }
  agent_->client_->DebuggerTaskStarted();
  if (v8_inspector::V8InspectorSession::canDispatchMethod(
          ToV8InspectorStringView(method))) {
    // Binary protocol messages are passed using 8-bit StringView.
    v8_session_->dispatchProtocolMessage(
        v8_inspector::StringView(data.data(), data.size()),
        ToV8InspectorStringView(fallthrough_data));
  } else {
    StringUtf8Adaptor UTF8(fallthrough_data);
    crdtp::Dispatchable dispatchable(crdtp::SpanFrom(data),
                                     std::string_view(UTF8.data(), UTF8.size()),
                                     /*fallthrough_callback=*/nullptr);
    // This message has already been checked by content::DevToolsSession.
    DCHECK(dispatchable.ok());
    inspector_backend_dispatcher_->Dispatch(dispatchable);
  }
  agent_->client_->DebuggerTaskFinished();
}

void DevToolsSession::DidStartProvisionalLoad(LocalFrame* frame) {
  if (agent_->inspected_frames_->Root() == frame) {
    UnpauseAndTerminate();
  }
}

void DevToolsSession::DidFailProvisionalLoad(LocalFrame* frame) {
  if (v8_session_ && agent_->inspected_frames_->Root() == frame) {
    v8_session_->setSkipAllPausesForInternalUse(false);
  }
}

void DevToolsSession::DidCommitLoad(LocalFrame* frame, DocumentLoader*) {
  for (wtf_size_t i = 0; i < agents_.size(); i++) {
    agents_[i]->DidCommitLoadForLocalFrame(frame);
  }
  if (v8_session_ && agent_->inspected_frames_->Root() == frame) {
    v8_session_->setSkipAllPausesForInternalUse(false);
  }
}

void DevToolsSession::PaintTiming(Document* document,
                                  const char* name,
                                  base::TimeTicks) {
  if (v8_session_ &&
      agent_->inspected_frames_->Root()->GetDocument() == document) {
    v8_session_->triggerPreciseCoverageDeltaUpdate(
        ToV8InspectorStringView(name));
  }
}

void DevToolsSession::DomContentLoadedEventFired(LocalFrame* local_frame) {
  if (v8_session_ && agent_->inspected_frames_->Root() == local_frame) {
    v8_session_->triggerPreciseCoverageDeltaUpdate(
        ToV8InspectorStringView("DomContentLoaded"));
  }
}

void DevToolsSession::SendProtocolResponse(
    int call_id,
    std::unique_ptr<protocol::Serializable> message) {
  SendProtocolResponse(call_id, message->Serialize());
}

void DevToolsSession::sendResponse(
    int call_id,
    std::unique_ptr<v8_inspector::StringBuffer> message) {
  SendProtocolResponse(call_id, Get8BitStringFrom(message.get()));
}

void DevToolsSession::SendProtocolResponse(int call_id,
                                           std::vector<uint8_t> message) {
  TRACE_EVENT("devtools", "DevToolsSession::SendProtocolResponse",
              perfetto::Flow::ProcessScoped(call_id), "call_id", call_id);
  if (IsDetached()) {
    return;
  }
  flushProtocolNotifications();
  if (v8_session_) {
    v8_session_state_cbor_.Set(v8_session_->state());
  }
  // Make tests more predictable by flushing all sessions before sending
  // protocol response in any of them.
  if (WebTestSupport::IsRunningWebTest()) {
    agent_->FlushProtocolNotifications();
  }

  host_remote_->DispatchProtocolResponse(
      FinalizeMessage(std::move(message), call_id), call_id,
      session_state_.TakeUpdates());
}

DevToolsSession::QueuedNotification::QueuedNotification(
    base::OnceCallback<std::vector<uint8_t>()> serialize)
    : serialize(std::move(serialize)) {}
DevToolsSession::QueuedNotification::QueuedNotification(
    mojom::blink::DevToolsNetworkEventPtr event)
    : network_event(std::move(event)) {}
DevToolsSession::QueuedNotification::QueuedNotification(QueuedNotification&&) =
    default;
DevToolsSession::QueuedNotification&
DevToolsSession::QueuedNotification::operator=(QueuedNotification&&) = default;
DevToolsSession::QueuedNotification::~QueuedNotification() = default;

void DevToolsSession::SendNetworkEvent(
    mojom::blink::DevToolsNetworkEventPtr event) {
  DCHECK(event);
  if (IsDetached()) {
    return;
  }
  // Queue typed Network reports alongside protocol notifications so
  // ReportNetworkEvent() and DispatchProtocolNotification() are sent on
  // `host_remote_` in strict FIFO order (for example, keeping
  // Network.requestWillBeSent ordered with Page.* and Runtime.* events) and
  // flush together in FlushProtocolNotifications().
  notification_queue_.push_back(QueuedNotification(std::move(event)));
}

void DevToolsSession::SendProtocolNotification(
    std::unique_ptr<protocol::Serializable> notification) {
  if (IsDetached()) {
    return;
  }
  notification_queue_.push_back(QueuedNotification(BindOnce(
      [](std::unique_ptr<protocol::Serializable> notification) {
        return notification->Serialize();
      },
      std::move(notification))));
}

void DevToolsSession::sendNotification(
    std::unique_ptr<v8_inspector::StringBuffer> notification) {
  if (IsDetached()) {
    return;
  }
  notification_queue_.push_back(QueuedNotification(BindOnce(
      [](std::unique_ptr<v8_inspector::StringBuffer> notification) {
        return Get8BitStringFrom(notification.get());
      },
      std::move(notification))));
}

void DevToolsSession::flushProtocolNotifications() {
  FlushProtocolNotifications();
}

DevToolsSession::DeferProtocolNotificationsScope::
    DeferProtocolNotificationsScope() {
  if (!g_outermost_defer_scope) {
    g_outermost_defer_scope = this;
  }
}

DevToolsSession::DeferProtocolNotificationsScope::
    ~DeferProtocolNotificationsScope() {
  if (g_outermost_defer_scope == this) {
    g_outermost_defer_scope = nullptr;
    for (DevToolsSession* session : deferred_sessions_) {
      session->FlushProtocolNotifications();
    }
  }
}

// static
DevToolsSession::DeferProtocolNotificationsScope*
DevToolsSession::DeferProtocolNotificationsScope::Current() {
  return g_outermost_defer_scope;
}

void DevToolsSession::DeferProtocolNotificationsScope::DeferSession(
    DevToolsSession* session) {
  DCHECK(session);
  if (deferred_sessions_.Find(session) == kNotFound) {
    deferred_sessions_.push_back(session);
  }
}

void DevToolsSession::FlushProtocolNotifications() {
  if (IsDetached()) {
    return;
  }
  if (auto* scope = DeferProtocolNotificationsScope::Current()) {
    scope->DeferSession(this);
    return;
  }
  // Only a handful of commands can be interrupting, and these generally
  // do not generate protocol notifications. However, flushing notifications
  // while interrupting may cause some undesired consequences, in particular
  // in case of CSS agent that performs non-trivial work upon flushing, so
  // defer it until handling a top-level command.
  if (agent_->IsInterruptingExecution()) {
    return;
  }
  for (wtf_size_t i = 0; i < agents_.size(); i++) {
    agents_[i]->FlushPendingProtocolNotifications();
  }
  if (!notification_queue_.size()) {
    return;
  }
  if (v8_session_) {
    bool has_protocol_notification = false;
    for (wtf_size_t i = 0; i < notification_queue_.size(); ++i) {
      if (!notification_queue_[i].network_event) {
        has_protocol_notification = true;
        break;
      }
    }
    if (has_protocol_notification) {
      v8_session_state_cbor_.Set(v8_session_->state());
    }
  }
  for (wtf_size_t i = 0; i < notification_queue_.size(); ++i) {
    if (notification_queue_[i].network_event) {
      host_remote_->ReportNetworkEvent(
          std::move(notification_queue_[i].network_event));
      continue;
    }
    host_remote_->DispatchProtocolNotification(
        FinalizeMessage(std::move(notification_queue_[i].serialize).Run(),
                        std::nullopt),
        session_state_.TakeUpdates());
  }
  notification_queue_.clear();
}

void DevToolsSession::Trace(Visitor* visitor) const {
  v8_inspector::V8Inspector::ManagedChannel::Trace(visitor);
  visitor->Trace(receiver_);
  visitor->Trace(host_remote_);
  visitor->Trace(agent_);
  visitor->Trace(agents_);
  visitor->Trace(injected_script_manager_);
}

blink::mojom::blink::DevToolsMessagePtr DevToolsSession::FinalizeMessage(
    std::vector<uint8_t> message,
    std::optional<int> call_id) const {
  std::vector<uint8_t> message_to_send = std::move(message);
  if (!session_id_.empty()) {
    crdtp::Status status = crdtp::cbor::AppendString8EntryToCBORMap(
        crdtp::SpanFrom(kSessionId), crdtp::SpanFrom(session_id_.Ascii()),
        &message_to_send);
    CHECK(status.ok()) << status.ToASCIIString();
  }
  if (!client_expects_binary_responses_) {
    std::vector<uint8_t> json;
    crdtp::Status status =
        crdtp::json::ConvertCBORToJSON(crdtp::SpanFrom(message_to_send), &json);
    if (status.error == crdtp::Error::CBOR_STACK_LIMIT_EXCEEDED &&
        call_id.has_value()) {
      return FinalizeMessage(
          crdtp::CreateErrorResponse(
              call_id.value(), crdtp::DispatchResponse::ServerError(
                                   "Failed to convert response to JSON: " +
                                   status.ToASCIIString()))
              ->Serialize(),
          std::nullopt);
    }
    CHECK(status.ok()) << status.ToASCIIString();
    message_to_send = std::move(json);
  }
  auto mojo_msg = mojom::blink::DevToolsMessage::New();
  mojo_msg->data = {message_to_send};
  return mojo_msg;
}

void DevToolsSession::UnpauseAndTerminate() {
  if (!v8_session_) {
    return;
  }
  v8_session_->setSkipAllPausesForInternalUse(true);
  v8_session_->resume(true /* terminate on resume */);
}

}  // namespace blink
