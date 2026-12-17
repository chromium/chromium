// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_RTC_TRANSPORT_RTC_TRANSPORT_DEPENDENCIES_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_RTC_TRANSPORT_RTC_TRANSPORT_DEPENDENCIES_H_

#include <memory>

#include "base/check.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "base/task/single_thread_task_runner.h"
#include "base/thread_annotations.h"
#include "base/threading/thread_checker.h"
#include "base/types/pass_key.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/execution_context/execution_context_lifecycle_observer.h"
#include "third_party/blink/renderer/modules/modules_export.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"
#include "third_party/blink/renderer/platform/p2p/port_allocator.h"
#include "third_party/blink/renderer/platform/supplementable.h"
#include "third_party/blink/renderer/platform/wtf/thread_safe_ref_counted.h"
#include "third_party/webrtc/api/environment/environment.h"

namespace blink {

class IpcNetworkManager;
class IpcPacketSocketFactory;
class P2PSocketDispatcher;

// Per-ExecutionContext state shared by all RtcTransports of that context.
//
// This object is garbage collected and lives on the context's thread. The
// parts that WebRTC uses on the network thread live in `NetworkState`, which
// is not garbage collected: the network thread is shared by all contexts in
// the process and must never depend on the Oilpan heap of any one of them,
// since e.g. a worker's heap can be terminated at any time.
class MODULES_EXPORT RtcTransportDependencies
    : public GarbageCollected<RtcTransportDependencies>,
      public Supplement<ExecutionContext>,
      public ExecutionContextLifecycleObserver {
 public:
  class NetworkState;
  struct MODULES_EXPORT NetworkStateTraits {
    // Deletes `state` on the network thread.
    static void Destruct(const NetworkState* state);
  };

  // Owns the IpcNetworkManager and IpcPacketSocketFactory of one context.
  // Constructed on the context's thread; from then on it is used and
  // destroyed on `NetworkTaskRunner()` only.
  //
  // Ref-counted because each port allocator returned by
  // `CreatePortAllocator()` holds a reference: it uses the socket factory and
  // the network manager, and the webrtc::DatagramConnection that owns the port
  // allocator can outlive both the RtcTransport and the context.
  class MODULES_EXPORT NetworkState
      : public ThreadSafeRefCounted<NetworkState, NetworkStateTraits> {
   public:
    explicit NetworkState(
        scoped_refptr<base::SingleThreadTaskRunner> network_task_runner);

    NetworkState(const NetworkState&) = delete;
    NetworkState& operator=(const NetworkState&) = delete;

    // Must run before any other method. RtcTransportDependencies posts it
    // right after construction, so it precedes any task that a user of
    // `GetNetworkState()` can post.
    void Initialize(scoped_refptr<P2PSocketDispatcher> p2p_socket_dispatcher);

    void ContextDestroyed();

    std::unique_ptr<P2PPortAllocator> CreatePortAllocator();

   private:
    friend class ThreadSafeRefCounted<NetworkState, NetworkStateTraits>;
    friend struct NetworkStateTraits;

    ~NetworkState();

    const scoped_refptr<base::SingleThreadTaskRunner> network_task_runner_;
    std::unique_ptr<IpcNetworkManager> network_manager_
        GUARDED_BY_CONTEXT(network_sequence_checker_);
    std::unique_ptr<IpcPacketSocketFactory> socket_factory_
        GUARDED_BY_CONTEXT(network_sequence_checker_);

    SEQUENCE_CHECKER(network_sequence_checker_);
  };

  static const char kSupplementName[];

  static scoped_refptr<base::SingleThreadTaskRunner> NetworkTaskRunner();
  static RtcTransportDependencies& From(ExecutionContext& context);

  RtcTransportDependencies(ExecutionContext& context,
                           base::PassKey<RtcTransportDependencies>);

  RtcTransportDependencies(const RtcTransportDependencies&) = delete;
  RtcTransportDependencies& operator=(const RtcTransportDependencies&) = delete;

  ~RtcTransportDependencies() override;

  // The context must not have been destroyed. Tasks that the caller posts to
  // `NetworkTaskRunner()` run after `NetworkState::Initialize()`, since the
  // network thread runs tasks in posting order.
  scoped_refptr<NetworkState> GetNetworkState() const {
    DCHECK(network_state_);
    return network_state_;
  }

  webrtc::Environment& Environment() { return webrtc_environment_; }

  void ContextDestroyed() override;

  void Trace(Visitor*) const override;

 private:
  // Null once the context has been destroyed.
  scoped_refptr<NetworkState> network_state_;
  webrtc::Environment webrtc_environment_;

  THREAD_CHECKER(thread_checker_);
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_RTC_TRANSPORT_RTC_TRANSPORT_DEPENDENCIES_H_
