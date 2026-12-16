// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_DEVTOOLS_SESSION_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_DEVTOOLS_SESSION_H_

#include <memory>
#include <type_traits>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "third_party/blink/public/mojom/devtools/devtools_agent.mojom-blink.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/inspector/inspector_session_state.h"
#include "third_party/blink/renderer/core/inspector/protocol/forward.h"
#include "third_party/blink/renderer/core/inspector/v8_session_holder.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_associated_receiver.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_associated_remote.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_wrapper_mode.h"
#include "third_party/blink/renderer/platform/wtf/forward.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "v8/include/v8-inspector-protocol.h"

namespace blink {

class DevToolsAgent;
class Document;
class DocumentLoader;
class InspectorAgent;
class LocalFrame;
class InspectorAccessibilityAgent;
class InspectorAdsAgent;
class InspectorAuditsAgent;
class InspectorCSSAgent;
class InspectorCacheStorageAgent;
class InspectorDOMAgent;
class InspectorDOMDebuggerAgent;
class InspectorDOMSnapshotAgent;
class InspectorEmulationAgent;
class InspectorInspectorAgent;
class InspectorIOAgent;
class InspectorLogAgent;
class InspectorNetworkAgent;
class InspectorOverlayAgent;
class InspectorPageAgent;
class InspectorInjectedScriptManager;
class InspectorPerformanceAgent;
class InspectorWebAudioAgent;
class InspectorWebMCPAgent;

class CORE_EXPORT DevToolsSession
    : public v8_inspector::V8Inspector::ManagedChannel,
      public mojom::blink::DevToolsSession,
      public protocol::FrontendChannel {
 public:
  DevToolsSession(
      DevToolsAgent*,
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
      scoped_refptr<base::SequencedTaskRunner> mojo_task_runner);
  DevToolsSession(const DevToolsSession&) = delete;
  DevToolsSession& operator=(const DevToolsSession&) = delete;
  ~DevToolsSession() override;

  void ConnectToV8(v8_inspector::V8Inspector*, int context_group_id);
  V8SessionHolder V8Session() { return v8_session_; }

  template <typename Agent, typename... Args>
  Agent* CreateAndAppend(Args&&... args) {
    if (!IsDomainAvailableToUntrustedClient<Agent>() && !client_is_trusted_) {
      return nullptr;
    }
    auto agent = MakeGarbageCollected<Agent>(std::forward<Args>(args)...);
    Append(agent);
    return agent;
  }
  void Detach();
  void DetachFromV8();
  void Trace(Visitor*) const override;

  // protocol::FrontendChannel implementation.
  void FlushProtocolNotifications() override;

  // Defers synchronous DevTools protocol notification flushes on the current
  // thread until the outermost scope exits. Use this around synchronous DOM or
  // style operations that may log console warnings or inspector issues while
  // holding references into mutable storage (such as Element attribute vectors)
  // that a re-entrant InspectorCSSAgent flush could reallocate.
  //
  // Scopes must be destroyed in strict LIFO order (e.g., do not destroy an
  // outer scope early via std::optional::reset() while an inner scope is still
  // alive, as that would flush deferred sessions prematurely).
  class CORE_EXPORT DeferProtocolNotificationsScope {
    STACK_ALLOCATED();

   public:
    DeferProtocolNotificationsScope();
    DeferProtocolNotificationsScope(const DeferProtocolNotificationsScope&) =
        delete;
    DeferProtocolNotificationsScope& operator=(
        const DeferProtocolNotificationsScope&) = delete;
    ~DeferProtocolNotificationsScope();

    // Returns the outermost active scope on the current thread, or nullptr.
    static DeferProtocolNotificationsScope* Current();

    // Queues `session` to be flushed when the outermost scope exits. `session`
    // must be non-null and is retained until the outermost scope exits.
    void DeferSession(DevToolsSession* session);

   private:
    HeapVector<Member<DevToolsSession>> deferred_sessions_;
  };

  // Core probes.
  void DidStartProvisionalLoad(LocalFrame*);
  void DidFailProvisionalLoad(LocalFrame*);
  void DidCommitLoad(LocalFrame*, DocumentLoader*);
  void PaintTiming(Document* document,
                   const char* name,
                   base::TimeTicks timestamp);
  void DomContentLoadedEventFired(LocalFrame*);

  const String& script_to_evaluate_on_load() const {
    return script_to_evaluate_on_load_;
  }

  InspectorInjectedScriptManager* InjectedScriptManager() const {
    return injected_script_manager_.Get();
  }

  bool client_is_trusted() const { return client_is_trusted_; }

  // Queues one CDP Network lifecycle event for the browser process, which
  // builds the CDP event from it. The event keeps its order relative to the
  // protocol notifications of this session. Used for all requests when
  // network::features::kDevToolsNetworkEventsInBrowser is enabled.
  void SendNetworkEvent(mojom::blink::DevToolsNetworkEventPtr event);

 private:
  class IOSession;

  // An entry of `notification_queue_`: a protocol notification to serialize,
  // or a typed Network event.
  struct QueuedNotification {
    explicit QueuedNotification(
        base::OnceCallback<std::vector<uint8_t>()> serialize);
    explicit QueuedNotification(mojom::blink::DevToolsNetworkEventPtr event);
    QueuedNotification(QueuedNotification&&);
    QueuedNotification& operator=(QueuedNotification&&);
    ~QueuedNotification();

    base::OnceCallback<std::vector<uint8_t>()> serialize;
    mojom::blink::DevToolsNetworkEventPtr network_event;
  };

  // mojom::blink::DevToolsSession implementation.
  void DispatchProtocolCommand(int call_id,
                               const String& method,
                               base::span<const uint8_t> message,
                               const String& fallthrough_data) override;
  void UnpauseAndTerminate() override;

  void DispatchProtocolCommandImpl(int call_id,
                                   const String& method,
                                   base::span<const uint8_t> message,
                                   const String& fallthrough_data);

  // protocol::FrontendChannel implementation.
  void SendProtocolResponse(
      int call_id,
      std::unique_ptr<protocol::Serializable> message) override;
  void SendProtocolNotification(
      std::unique_ptr<protocol::Serializable> message) override;

  // v8_inspector::V8Inspector::Channel implementation.
  void sendResponse(
      int call_id,
      std::unique_ptr<v8_inspector::StringBuffer> message) override;
  void sendNotification(
      std::unique_ptr<v8_inspector::StringBuffer> message) override;
  void flushProtocolNotifications() override;

  bool IsDetached();
  void SendProtocolResponse(int call_id, std::vector<uint8_t> message);

  // Converts to JSON if requested by the client.
  blink::mojom::blink::DevToolsMessagePtr FinalizeMessage(
      std::vector<uint8_t> message,
      std::optional<int> call_id) const;

  template <typename T>
  bool IsDomainAvailableToUntrustedClient() {
    return std::disjunction_v<std::is_same<T, InspectorAdsAgent>,
                              std::is_same<T, InspectorAuditsAgent>,
                              std::is_same<T, InspectorCSSAgent>,
                              std::is_same<T, InspectorCacheStorageAgent>,
                              std::is_same<T, InspectorAccessibilityAgent>,
                              std::is_same<T, InspectorDOMAgent>,
                              std::is_same<T, InspectorDOMDebuggerAgent>,
                              std::is_same<T, InspectorDOMSnapshotAgent>,
                              std::is_same<T, InspectorEmulationAgent>,
                              std::is_same<T, InspectorInspectorAgent>,
                              std::is_same<T, InspectorIOAgent>,
                              std::is_same<T, InspectorLogAgent>,
                              std::is_same<T, InspectorNetworkAgent>,
                              std::is_same<T, InspectorOverlayAgent>,
                              std::is_same<T, InspectorPageAgent>,
                              std::is_same<T, InspectorPerformanceAgent>,
                              std::is_same<T, InspectorWebAudioAgent>,
                              std::is_same<T, InspectorWebMCPAgent>>;
  }
  void Append(InspectorAgent*);

  Member<DevToolsAgent> agent_;
  // DevToolsSession is not tied to ExecutionContext
  HeapMojoAssociatedReceiver<mojom::blink::DevToolsSession, DevToolsSession>
      receiver_{this, nullptr};
  // DevToolsSession is not tied to ExecutionContext
  HeapMojoAssociatedRemote<mojom::blink::DevToolsSessionHost> host_remote_{
      nullptr};
  raw_ptr<IOSession, UnprotectedInRelease | DanglingUntriaged> io_session_;
  V8SessionHolder v8_session_;
  std::unique_ptr<protocol::UberDispatcher> inspector_backend_dispatcher_;
  InspectorSessionState session_state_;
  HeapVector<Member<InspectorAgent>> agents_;
  // Notifications are lazily serialized to shift the serialization overhead
  // from performance measurements. We may want to revisit this.
  // See https://bugs.chromium.org/p/chromium/issues/detail?id=1044989#c8
  Vector<QueuedNotification> notification_queue_;
  const bool client_expects_binary_responses_;
  const bool client_is_trusted_;
  InspectorAgentState v8_session_state_;
  InspectorAgentState::Bytes v8_session_state_cbor_;
  String script_to_evaluate_on_load_;
  const String session_id_;
  // This is only relevant until the initial attach to v8 and is never reset
  // once the session stops waiting.
  const bool session_waits_for_debugger_;
  Member<InspectorInjectedScriptManager> injected_script_manager_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_DEVTOOLS_SESSION_H_
