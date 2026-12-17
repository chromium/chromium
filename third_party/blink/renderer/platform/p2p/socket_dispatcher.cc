// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/p2p/socket_dispatcher.h"

#include <utility>
#include <vector>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/types/pass_key.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "services/network/public/cpp/p2p_param_traits.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/platform/context_lifecycle_observer.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_receiver.h"
#include "third_party/blink/renderer/platform/mojo/mojo_binding_context.h"
#include "third_party/blink/renderer/platform/p2p/network_list_observer.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/scheduler/public/worker_pool.h"
#include "third_party/blink/renderer/platform/supplementable.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

// TODO(crbug.com/443019066): Remove this kill switch once the new behavior has
// reached stable.
BASE_FEATURE(kWebRtcP2PSocketManagerOnThreadPool,
             base::FEATURE_ENABLED_BY_DEFAULT);

class P2PSocketDispatcher::ContextClient final
    : public GarbageCollected<ContextClient>,
      public Supplement<MojoBindingContext>,
      public ContextLifecycleObserver,
      public network::mojom::blink::P2PNetworkNotificationClient {
 public:
  static const char kSupplementName[];

  explicit ContextClient(MojoBindingContext& context,
                         base::PassKey<P2PSocketDispatcher>)
      : Supplement(context),
        // TODO(crbug.com/443019066): The dispatcher posts its tasks for this
        // object to the default task runner of the thread, which keeps running
        // while the context is paused or frozen, e.g. in the back/forward
        // cache. Find out whether reconnecting after a connection error can
        // then request a P2PSocketManager for a frozen context, and whether
        // these tasks should use a task runner of the context instead. Also
        // use a single task type for `network_notification_client_receiver_`,
        // which is bound with two different ones below.
        dispatcher_(base::AdoptRef(new P2PSocketDispatcher(
            base::SingleThreadTaskRunner::GetCurrentDefault(),
            MakeCrossThreadWeakHandle(this)))),
        // A destroyed context no longer notifies its observers, and they must
        // not be registered with it.
        network_notification_client_receiver_(
            this,
            context.IsContextDestroyed() ? nullptr : &context) {
    if (context.IsContextDestroyed()) {
      dispatcher_->OnContextDestroyed();
    } else {
      SetContextLifecycleNotifier(&context);
    }
  }

  ContextClient(const ContextClient&) = delete;
  ContextClient& operator=(const ContextClient&) = delete;
  ~ContextClient() override = default;

  scoped_refptr<P2PSocketDispatcher> dispatcher() const { return dispatcher_; }

  void RequestInterface(
      mojo::PendingReceiver<network::mojom::blink::P2PSocketManager> receiver) {
    DCHECK(dispatcher_->context_task_runner_->BelongsToCurrentThread());
    if (GetSupplementable()->IsContextDestroyed()) {
      return;
    }
    GetSupplementable()->GetBrowserInterfaceBroker().GetInterface(
        std::move(receiver));
  }

  void RequestNetworkEventsIfNecessary() {
    CHECK(dispatcher_->context_task_runner_->BelongsToCurrentThread());
    if (GetSupplementable()->IsContextDestroyed()) {
      return;
    }
    if (network_notification_client_receiver_.is_bound()) {
      std::vector<net::NetworkInterface> copy(networks_.begin(),
                                              networks_.end());
      dispatcher_->NotifyNetworkListChanged(std::move(copy),
                                            default_ipv4_local_address_,
                                            default_ipv6_local_address_);
    } else {
      auto socket_manager = dispatcher_->GetP2PSocketManager();
      if (!socket_manager) {
        return;
      }
      socket_manager->StartNetworkNotifications(
          network_notification_client_receiver_.BindNewPipeAndPassRemote(
              GetSupplementable()->GetTaskRunner(TaskType::kMiscPlatformAPI)));
    }
  }

  void OnConnectionError() {
    DCHECK(dispatcher_->context_task_runner_->BelongsToCurrentThread());
    dispatcher_->ResetP2PSocketManager();
    if (GetSupplementable()->IsContextDestroyed()) {
      return;
    }
    // Attempt to reconnect in case the network service crashed and is being
    // restarted.
    dispatcher_->context_task_runner_->PostTask(
        FROM_HERE, BindOnce(&ContextClient::ReconnectP2PSocketManager,
                            WrapWeakPersistent(this)));
  }

  void ContextDestroyed() override {
    network_notification_client_receiver_.reset();
    dispatcher_->OnContextDestroyed();
  }

  void Trace(Visitor* visitor) const override {
    Supplement<MojoBindingContext>::Trace(visitor);
    ContextLifecycleObserver::Trace(visitor);
    visitor->Trace(network_notification_client_receiver_);
  }

 private:
  // network::mojom::blink::P2PNetworkNotificationClient interface.
  void NetworkListChanged(
      const Vector<net::NetworkInterface>& networks,
      const net::IPAddress& default_ipv4_local_address,
      const net::IPAddress& default_ipv6_local_address) override {
    DCHECK(dispatcher_->context_task_runner_->BelongsToCurrentThread());
    networks_ = networks;
    default_ipv4_local_address_ = default_ipv4_local_address;
    default_ipv6_local_address_ = default_ipv6_local_address;

    std::vector<net::NetworkInterface> copy(networks.begin(), networks.end());
    dispatcher_->NotifyNetworkListChanged(std::move(copy),
                                          default_ipv4_local_address,
                                          default_ipv6_local_address);
  }

  void ReconnectP2PSocketManager() {
    DCHECK(dispatcher_->context_task_runner_->BelongsToCurrentThread());
    network_notification_client_receiver_.reset();
    if (GetSupplementable()->IsContextDestroyed()) {
      return;
    }
    auto socket_manager = dispatcher_->GetP2PSocketManager();
    if (!socket_manager) {
      return;
    }
    socket_manager->StartNetworkNotifications(
        network_notification_client_receiver_.BindNewPipeAndPassRemote(
            GetSupplementable()->GetTaskRunner(TaskType::kNetworking)));
  }

  scoped_refptr<P2PSocketDispatcher> dispatcher_;

  // Cached from last `NetworkListChanged` call.
  Vector<net::NetworkInterface> networks_;
  net::IPAddress default_ipv4_local_address_;
  net::IPAddress default_ipv6_local_address_;

  HeapMojoReceiver<network::mojom::blink::P2PNetworkNotificationClient,
                   ContextClient>
      network_notification_client_receiver_;
};

const char P2PSocketDispatcher::ContextClient::kSupplementName[] =
    "P2PSocketDispatcher";

// static
scoped_refptr<P2PSocketDispatcher> P2PSocketDispatcher::From(
    MojoBindingContext& context) {
  auto* supplement =
      Supplement<MojoBindingContext>::From<ContextClient>(context);
  if (!supplement) {
    supplement = MakeGarbageCollected<ContextClient>(
        context, base::PassKey<P2PSocketDispatcher>());
    Supplement<MojoBindingContext>::ProvideTo(context, supplement);
  }
  return supplement->dispatcher();
}

P2PSocketDispatcher::P2PSocketDispatcher(
    scoped_refptr<base::SingleThreadTaskRunner> context_task_runner,
    CrossThreadWeakHandle<ContextClient> context_client)
    : context_task_runner_(std::move(context_task_runner)),
      context_client_(std::move(context_client)),
      mojo_task_runner_(
          base::FeatureList::IsEnabled(kWebRtcP2PSocketManagerOnThreadPool)
              ? worker_pool::CreateSequencedTaskRunner({})
              : nullptr),
      network_list_observers_(
          new base::ObserverListThreadSafe<blink::NetworkListObserver>()) {}

P2PSocketDispatcher::~P2PSocketDispatcher() = default;

void P2PSocketDispatcher::AddNetworkListObserver(
    blink::NetworkListObserver* network_list_observer) {
  network_list_observers_->AddObserver(network_list_observer);
  {
    base::AutoLock lock(p2p_socket_manager_lock_);
    if (context_destroyed_) {
      return;
    }
  }
  PostCrossThreadTask(
      *context_task_runner_, FROM_HERE,
      CrossThreadBindOnce(
          &ContextClient::RequestNetworkEventsIfNecessary,
          MakeUnwrappingCrossThreadWeakHandle(context_client_)));
}

void P2PSocketDispatcher::RemoveNetworkListObserver(
    blink::NetworkListObserver* network_list_observer) {
  network_list_observers_->RemoveObserver(network_list_observer);
}

mojo::SharedRemote<network::mojom::blink::P2PSocketManager>
P2PSocketDispatcher::GetP2PSocketManager() {
  mojo::PendingReceiver<network::mojom::blink::P2PSocketManager> receiver;
  mojo::SharedRemote<network::mojom::blink::P2PSocketManager> socket_manager;
  {
    base::AutoLock lock(p2p_socket_manager_lock_);
    if (context_destroyed_) {
      return {};
    }
    if (!p2p_socket_manager_) {
      mojo::PendingRemote<network::mojom::blink::P2PSocketManager>
          p2p_socket_manager;
      receiver = p2p_socket_manager.InitWithNewPipeAndPassReceiver();
      p2p_socket_manager_ =
          mojo::SharedRemote<network::mojom::blink::P2PSocketManager>(
              std::move(p2p_socket_manager), mojo_task_runner_);
    }
    socket_manager = p2p_socket_manager_;
  }
  // The rest of the set-up of a new connection is done without the lock:
  // creating a cross-thread handle takes a process-wide Oilpan lock, that a
  // garbage collection on any thread can hold for a long time.
  if (receiver.is_valid()) {
    socket_manager.set_disconnect_handler(
        ConvertToBaseOnceCallback(CrossThreadBindOnce(
            &ContextClient::OnConnectionError,
            MakeUnwrappingCrossThreadWeakHandle(context_client_))),
        context_task_runner_);
    // The receiver end can only be handed to the browser on the context's
    // thread. Calls made on `socket_manager` in the meantime are queued.
    PostCrossThreadTask(*context_task_runner_, FROM_HERE,
                        CrossThreadBindOnce(&ContextClient::RequestInterface,
                                            MakeUnwrappingCrossThreadWeakHandle(
                                                context_client_),
                                            std::move(receiver)));
  }
  return socket_manager;
}

void P2PSocketDispatcher::OnContextDestroyed() {
  // No new connection is made from here on. The existing one is not closed
  // until the dispatcher is destroyed: the P2PSocketManager at its other end
  // destroys the sockets that were created through it as soon as it is
  // disconnected. Their users learn about the destruction of the context on
  // their own, possibly later than this, and may send on them while they shut
  // down.
  base::AutoLock lock(p2p_socket_manager_lock_);
  context_destroyed_ = true;
}

void P2PSocketDispatcher::ResetP2PSocketManager() {
  // Released after the lock.
  mojo::SharedRemote<network::mojom::blink::P2PSocketManager> socket_manager;
  {
    base::AutoLock lock(p2p_socket_manager_lock_);
    socket_manager = std::exchange(p2p_socket_manager_, {});
  }
}

void P2PSocketDispatcher::NotifyNetworkListChanged(
    std::vector<net::NetworkInterface> networks,
    const net::IPAddress& default_ipv4_local_address,
    const net::IPAddress& default_ipv6_local_address) {
  network_list_observers_->Notify(
      FROM_HERE, &blink::NetworkListObserver::OnNetworkListChanged,
      std::move(networks), default_ipv4_local_address,
      default_ipv6_local_address);
}

}  // namespace blink
