// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/rtc_transport/rtc_transport_dependencies.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/synchronization/waitable_event.h"
#include "base/threading/thread.h"
#include "base/types/pass_key.h"
#include "components/webrtc/thread_wrapper.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/execution_context/execution_context_lifecycle_observer.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"
#include "third_party/blink/renderer/platform/p2p/filtering_network_manager.h"
#include "third_party/blink/renderer/platform/p2p/ipc_network_manager.h"
#include "third_party/blink/renderer/platform/p2p/ipc_socket_factory.h"
#include "third_party/blink/renderer/platform/p2p/port_allocator.h"
#include "third_party/blink/renderer/platform/p2p/socket_dispatcher.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/supplementable.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/webrtc/api/environment/environment_factory.h"
#include "third_party/webrtc/p2p/base/port_allocator.h"

namespace blink {
namespace {
// Compare to the traffic annotation tag in PeerConnectionDependencyFactory.
constexpr net::NetworkTrafficAnnotationTag kRtcTransportTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("webrtc_rtc_transport", R"(
        semantics {
          sender: "WebRTC RtcTransport"
          description:
            "WebRTC RtcTransport is an API providing web applications with "
            "Real Time Communication (RTC) capabilities. It is used to establish a "
            "secure session with a remote peer, transmitting and receiving "
            "audio, video and potentially other data."
          trigger:
            "Application creates an RtcTransport object and connects it to a "
            "remote peer by exchanging ICE candidates and DTLS negotiation."
          user_data: {
            type: WEB_CONTENT
          }
          data:
            "Media encrypted using DTLS or DTLS-SRTP, and protocol-level messages for "
            "the various subprotocols employed by WebRTC (including ICE, DTLS, "
            "RTCP, etc.). Note that ICE connectivity checks may leak the "
            "user's IP address(es), subject to the restrictions/guidance in "
            "https://datatracker.ietf.org/doc/draft-ietf-rtcweb-ip-handling."
          destination: OTHER
          destination_other:
            "A destination determined by the web application that created the "
            "connection."
          internal: {
            contacts: {
              owners: "third_party/blink/renderer/modules/peerconnection/OWNERS"
            }
          }
          last_reviewed: "2025-09-19"
        }
        policy {
          cookies_allowed: NO
          setting:
            "This feature cannot be disabled in settings, but it won't be used "
            "unless the application creates an RtcTransport. Media can "
            "only be captured with user's consent, but data may be sent "
            "without that."
          policy_exception_justification:
            "Not implemented. 'WebRtcUdpPortRange' policy can limit the range "
            "of ports used by WebRTC, but there is no policy to generally "
            "block it."
        }
    )");

// Base class of RtcTransportPortAllocator, see below.
class NetworkStateHolder {
 protected:
  explicit NetworkStateHolder(
      scoped_refptr<RtcTransportDependencies::NetworkState> network_state)
      : network_state_(std::move(network_state)) {}
  ~NetworkStateHolder() = default;

 private:
  const scoped_refptr<RtcTransportDependencies::NetworkState> network_state_;
};

// A P2PPortAllocator that keeps the NetworkState it was created from alive.
//
// webrtc::BasicPortAllocator uses the socket factory owned by NetworkState
// through a raw pointer, so the reference to NetworkState must not be released
// until ~BasicPortAllocator() has run. A member would be destroyed before the
// base classes, so the reference lives in a base class that precedes
// P2PPortAllocator instead (the "base-from-member" idiom).
class RtcTransportPortAllocator final : private NetworkStateHolder,
                                        public P2PPortAllocator {
 public:
  RtcTransportPortAllocator(
      scoped_refptr<RtcTransportDependencies::NetworkState> network_state,
      std::unique_ptr<webrtc::NetworkManager> network_manager,
      webrtc::PacketSocketFactory* socket_factory,
      const Config& config)
      : NetworkStateHolder(std::move(network_state)),
        P2PPortAllocator(std::move(network_manager),
                         socket_factory,
                         config,
                         /*lna_permission_factory=*/nullptr) {}
};

}  // namespace

using PassKey = base::PassKey<RtcTransportDependencies>;

// static
void RtcTransportDependencies::NetworkStateTraits::Destruct(
    const NetworkState* state) {
  if (!state->network_task_runner_->RunsTasksInCurrentSequence()) {
    PostCrossThreadTask(*state->network_task_runner_, FROM_HERE,
                        CrossThreadBindOnce(&NetworkStateTraits::Destruct,
                                            CrossThreadUnretained(state)));
    return;
  }
  delete state;
}

RtcTransportDependencies::NetworkState::NetworkState(
    scoped_refptr<base::SingleThreadTaskRunner> network_task_runner)
    : network_task_runner_(std::move(network_task_runner)) {
  // Constructed on the context's thread, used on the network thread.
  DETACH_FROM_SEQUENCE(network_sequence_checker_);
}

RtcTransportDependencies::NetworkState::~NetworkState() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(network_sequence_checker_);
}

void RtcTransportDependencies::NetworkState::Initialize(
    scoped_refptr<P2PSocketDispatcher> p2p_socket_dispatcher) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(network_sequence_checker_);
  // IpcNetworkManager receives network list updates on the sequence it is
  // created on, so it has to be created here rather than in the constructor.
  network_manager_ = std::make_unique<IpcNetworkManager>(
      p2p_socket_dispatcher, /*mdns_responder=*/nullptr);
  socket_factory_ = std::make_unique<IpcPacketSocketFactory>(
      std::move(p2p_socket_dispatcher), kRtcTransportTrafficAnnotation,
      /*batch_udp_packets=*/true);
}

void RtcTransportDependencies::NetworkState::ContextDestroyed() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(network_sequence_checker_);
  network_manager_->ContextDestroyed();
}

std::unique_ptr<P2PPortAllocator>
RtcTransportDependencies::NetworkState::CreatePortAllocator() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(network_sequence_checker_);
  CHECK(network_manager_);
  CHECK(socket_factory_);
  auto network_manager = std::make_unique<FilteringNetworkManager>(
      network_manager_.get(), /*media_permission=*/nullptr,
      /*allow_mdns_obfuscation=*/true);

  auto port_allocator = std::make_unique<RtcTransportPortAllocator>(
      scoped_refptr<NetworkState>(this), std::move(network_manager),
      socket_factory_.get(), P2PPortAllocator::Config());

  int port_allocator_flags = port_allocator->flags();
  port_allocator_flags |= webrtc::PORTALLOCATOR_ENABLE_SHARED_SOCKET |
                          webrtc::PORTALLOCATOR_ENABLE_IPV6 |
                          webrtc::PORTALLOCATOR_ENABLE_IPV6_ON_WIFI |
                          webrtc::PORTALLOCATOR_DISABLE_TCP;
  port_allocator->set_flags(port_allocator_flags);

  return port_allocator;
}

class RtcTransportProcessWideDeps {
 public:
  RtcTransportProcessWideDeps() : network_thread_("RtcTransport_network") {
    network_thread_.StartWithOptions(
        base::Thread::Options(base::ThreadType::kDefault));

    base::WaitableEvent network_thread_wrapped;
    PostCrossThreadTask(
        *network_thread_.task_runner(), FROM_HERE,
        CrossThreadBindOnce(
            [](base::WaitableEvent* event) {
              webrtc::ThreadWrapper::EnsureForCurrentMessageLoop();
              webrtc::ThreadWrapper::current()->set_send_allowed(true);
              event->Signal();
            },
            CrossThreadUnretained(&network_thread_wrapped)));
    network_thread_wrapped.Wait();
  }

  ~RtcTransportProcessWideDeps() = default;

  base::Thread& GetNetworkThread() { return network_thread_; }

 private:
  base::Thread network_thread_;
};

RtcTransportProcessWideDeps& ProcessWideDeps() {
  static base::NoDestructor<RtcTransportProcessWideDeps> instance;
  return *instance;
}

// static
const char RtcTransportDependencies::kSupplementName[] =
    "RtcTransportDependencies";

// static
scoped_refptr<base::SingleThreadTaskRunner>
RtcTransportDependencies::NetworkTaskRunner() {
  return ProcessWideDeps().GetNetworkThread().task_runner();
}

// static
RtcTransportDependencies& RtcTransportDependencies::From(
    ExecutionContext& context) {
  CHECK(!context.IsContextDestroyed());
  RtcTransportDependencies* supplement =
      Supplement<ExecutionContext>::From<RtcTransportDependencies>(context);
  if (!supplement) {
    supplement =
        MakeGarbageCollected<RtcTransportDependencies>(context, PassKey());
    ProvideTo(context, supplement);
  }
  return *supplement;
}

RtcTransportDependencies::RtcTransportDependencies(ExecutionContext& context,
                                                   PassKey)
    : Supplement(context),
      ExecutionContextLifecycleObserver(&context),
      network_state_(base::MakeRefCounted<NetworkState>(NetworkTaskRunner())),
      webrtc_environment_(webrtc::EnvironmentFactory().Create()) {
  PostCrossThreadTask(
      *NetworkTaskRunner(), FROM_HERE,
      CrossThreadBindOnce(&NetworkState::Initialize, network_state_,
                          P2PSocketDispatcher::From(context)));
}

RtcTransportDependencies::~RtcTransportDependencies() = default;

void RtcTransportDependencies::ContextDestroyed() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  DCHECK(network_state_);
  // Port allocators may keep the NetworkState alive beyond this point.
  PostCrossThreadTask(*NetworkTaskRunner(), FROM_HERE,
                      CrossThreadBindOnce(&NetworkState::ContextDestroyed,
                                          std::move(network_state_)));
}

void RtcTransportDependencies::Trace(Visitor* visitor) const {
  Supplement<ExecutionContext>::Trace(visitor);
  ExecutionContextLifecycleObserver::Trace(visitor);
}

}  // namespace blink
