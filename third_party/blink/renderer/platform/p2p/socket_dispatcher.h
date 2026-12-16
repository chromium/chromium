// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_P2P_SOCKET_DISPATCHER_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_P2P_SOCKET_DISPATCHER_H_

#include <stdint.h>

#include <vector>

#include "base/feature_list.h"
#include "base/memory/scoped_refptr.h"
#include "base/observer_list_threadsafe.h"
#include "base/synchronization/lock.h"
#include "mojo/public/cpp/bindings/shared_remote.h"
#include "net/base/ip_address.h"
#include "net/base/network_interfaces.h"
#include "services/network/public/mojom/p2p.mojom-blink.h"
#include "third_party/blink/renderer/platform/heap/cross_thread_handle.h"
#include "third_party/blink/renderer/platform/p2p/network_list_manager.h"
#include "third_party/blink/renderer/platform/platform_export.h"

namespace base {
class SequencedTaskRunner;
class SingleThreadTaskRunner;
}  // namespace base

namespace blink {
class MojoBindingContext;
class NetworkListObserver;

// When enabled, a P2PSocketDispatcher binds its connection to the
// P2PSocketManager to a thread pool sequence. When disabled, the connection is
// bound to the thread that first asks for it, as it used to be. Kill switch.
PLATFORM_EXPORT BASE_DECLARE_FEATURE(kWebRtcP2PSocketManagerOnThreadPool);

// Gives WebRTC threads access to the P2PSocketManager and the network list of
// one MojoBindingContext (a window or a worker).
//
// Obtained on the context's thread via `From()`. The returned object is
// thread-safe and ref-counted rather than garbage collected, so that the WebRTC
// network thread can keep using it without racing against the termination of
// the context's Oilpan heap. Once the context is destroyed, the dispatcher
// stops handing out P2PSocketManager connections. A connection that it has
// made by then stays open until the dispatcher itself is destroyed.
//
// Everything that has to stay on the context's thread (the interface broker,
// the P2PNetworkNotificationClient receiver) lives in `ContextClient`, a
// garbage collected supplement of the context. The dispatcher only ever
// reaches it by posting tasks bound to a weak cross-thread handle.
class PLATFORM_EXPORT P2PSocketDispatcher final : public NetworkListManager {
 public:
  static scoped_refptr<P2PSocketDispatcher> From(MojoBindingContext& context);

  P2PSocketDispatcher(const P2PSocketDispatcher&) = delete;
  P2PSocketDispatcher& operator=(const P2PSocketDispatcher&) = delete;

  // blink::NetworkListManager interface:
  void AddNetworkListObserver(
      blink::NetworkListObserver* network_list_observer) override;
  void RemoveNetworkListObserver(
      blink::NetworkListObserver* network_list_observer) override;

  // Returns an unbound SharedRemote if the context has been destroyed. Can be
  // called on any thread.
  mojo::SharedRemote<network::mojom::blink::P2PSocketManager>
  GetP2PSocketManager();

 private:
  class ContextClient;

  P2PSocketDispatcher(
      scoped_refptr<base::SingleThreadTaskRunner> context_task_runner,
      CrossThreadWeakHandle<ContextClient> context_client);
  ~P2PSocketDispatcher() override;

  void OnContextDestroyed();
  void ResetP2PSocketManager();
  void NotifyNetworkListChanged(
      std::vector<net::NetworkInterface> networks,
      const net::IPAddress& default_ipv4_local_address,
      const net::IPAddress& default_ipv6_local_address);

  const scoped_refptr<base::SingleThreadTaskRunner> context_task_runner_;
  const CrossThreadWeakHandle<ContextClient> context_client_;

  // The sequence `p2p_socket_manager_` is bound to. Every call on a
  // SharedRemote hops through its bound sequence, and the underlying Remote is
  // destroyed there. A thread pool sequence, unlike the context's thread, is
  // never blocked by script and outlives a terminated worker. Null if
  // kWebRtcP2PSocketManagerOnThreadPool is disabled, which binds
  // `p2p_socket_manager_` to the sequence that it is created on.
  const scoped_refptr<base::SequencedTaskRunner> mojo_task_runner_;

  // TODO(crbug.com/787254): When moving NetworkListObserver to Oilpan,
  // thread-safety needs to be taken into account.
  scoped_refptr<base::ObserverListThreadSafe<blink::NetworkListObserver>>
      network_list_observers_;

  base::Lock p2p_socket_manager_lock_;
  bool context_destroyed_ GUARDED_BY(p2p_socket_manager_lock_) = false;
  mojo::SharedRemote<network::mojom::blink::P2PSocketManager>
      p2p_socket_manager_ GUARDED_BY(p2p_socket_manager_lock_);
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_P2P_SOCKET_DISPATCHER_H_
