// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PERFORMANCE_MANAGER_WORKER_WATCHER_H_
#define COMPONENTS_PERFORMANCE_MANAGER_WORKER_WATCHER_H_

#include <memory>
#include <optional>
#include <string>
#include <variant>

#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "base/types/id_type.h"
#include "components/performance_manager/service_worker_context_adapter.h"
#include "content/public/browser/dedicated_worker_service.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/service_worker_context_observer.h"
#include "content/public/browser/shared_worker_service.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_database.mojom-forward.h"

namespace performance_manager {

class FrameNodeImpl;
class FrameNodeSource;
class WorkerNodeImpl;

// This class keeps track of running workers of all types for a single browser
// context and handles the ownership of the worker nodes.
//
// It also keeps track of the clients of every worker and reflects them as edges
// in the graph. A client is either a frame, a dedicated worker or a shared
// worker:
// - A dedicated worker has a single client: the frame or the dedicated worker
//   that created it.
// - A shared worker can have any number of frame clients.
// - A service worker can have any number of clients of all types. For frame
//   clients, the client is only known once the navigation has committed to a
//   RenderFrameHost. Clients can also be added while the service worker is not
//   running.
//
// Notifications about the lifetime of the nodes and about the connections
// between them come from independent sources and are not ordered relative to
// each other. For example, a connection may be added for a frame that has no
// frame node, or a frame node may be removed before its connections. To handle
// this, all connections are tracked in `connections_`, regardless of the
// existence of the nodes, and the graph edges are derived from it.
class WorkerWatcher : public content::DedicatedWorkerService::Observer,
                      public content::SharedWorkerService::Observer,
                      public content::ServiceWorkerContextObserver {
 public:
  WorkerWatcher(const base::UnguessableToken& browser_context_id,
                content::DedicatedWorkerService* dedicated_worker_service,
                content::SharedWorkerService* shared_worker_service,
                ServiceWorkerContextAdapter* service_worker_context_adapter,
                FrameNodeSource* frame_node_source);

  WorkerWatcher(const WorkerWatcher&) = delete;
  WorkerWatcher& operator=(const WorkerWatcher&) = delete;

  ~WorkerWatcher() override;

  // Cleans up this instance and ensures shared worker nodes are correctly
  // destroyed on the PM graph.
  void TearDown();

  // content::DedicatedWorkerService::Observer:
  void OnWorkerCreated(
      const blink::DedicatedWorkerToken& dedicated_worker_token,
      content::ChildProcessId worker_process_id,
      const url::Origin& security_origin,
      content::DedicatedWorkerCreator creator) override;
  void OnBeforeWorkerDestroyed(
      const blink::DedicatedWorkerToken& dedicated_worker_token,
      content::DedicatedWorkerCreator creator) override;
  void OnFinalResponseURLDetermined(
      const blink::DedicatedWorkerToken& dedicated_worker_token,
      const GURL& url) override;

  // content::SharedWorkerService::Observer:
  void OnWorkerCreated(const blink::SharedWorkerToken& shared_worker_token,
                       content::ChildProcessId worker_process_id,
                       const url::Origin& security_origin,
                       const base::UnguessableToken& dev_tools_token) override;
  void OnBeforeWorkerDestroyed(
      const blink::SharedWorkerToken& shared_worker_token) override;
  void OnFinalResponseURLDetermined(
      const blink::SharedWorkerToken& shared_worker_token,
      const GURL& url) override;
  void OnClientAdded(
      const blink::SharedWorkerToken& shared_worker_token,
      content::GlobalRenderFrameHostId render_frame_host_id) override;
  void OnClientRemoved(
      const blink::SharedWorkerToken& shared_worker_token,
      content::GlobalRenderFrameHostId render_frame_host_id) override;

  // content::ServiceWorkerContextObserver:
  void OnVersionStartedRunning(
      int64_t version_id,
      const content::ServiceWorkerRunningInfo& running_info) override;
  void OnVersionStoppedRunning(int64_t version_id) override;
  void OnControlleeAdded(
      int64_t version_id,
      const std::string& client_uuid,
      const content::ServiceWorkerClientInfo& client_info) override;
  void OnControlleeRemoved(int64_t version_id,
                           const std::string& client_uuid) override;
  void OnControlleeNavigationCommitted(
      int64_t version_id,
      const std::string& client_uuid,
      content::GlobalRenderFrameHostId render_frame_host_id) override;

  // Searches all node maps for a WorkerNode matching the given `token`.
  // Exposed so that accessors performance_manager.h can look up WorkerNodes on
  // the UI thread.
  WorkerNodeImpl* FindWorkerNodeForToken(const blink::WorkerToken& token) const;

 private:
  // Identifies the client side of a connection.
  using ClientId = std::variant<content::GlobalRenderFrameHostId,
                                blink::DedicatedWorkerToken,
                                blink::SharedWorkerToken>;

  // Service worker version IDs are plain int64_t in content. Wrap them so that
  // they can't be confused with other integers.
  using ServiceWorkerVersionId =
      base::IdType<class ServiceWorkerVersionIdTag,
                   int64_t,
                   blink::mojom::kInvalidServiceWorkerVersionId>;

  // Identifies the worker side of a connection. Service workers are identified
  // by their version ID because their token changes every time they start.
  using WorkerId = std::variant<blink::DedicatedWorkerToken,
                                blink::SharedWorkerToken,
                                ServiceWorkerVersionId>;

  // Identifies a connection between a client and a worker. Service worker
  // connections use generated keys.
  using ConnectionKey = base::IdType64<class ConnectionKeyTag>;

  // Dedicated and shared workers have at most one connection per client, so
  // they don't need a key. They use this one so that all worker types can share
  // the same connection tracking code.
  static constexpr ConnectionKey kSingleConnectionKey{};

  // The connections between a client and a worker.
  struct Connections {
    Connections();
    Connections(const Connections&);
    Connections(Connections&&);
    Connections& operator=(const Connections&);
    Connections& operator=(Connections&&);
    ~Connections();

    // Connections that are reflected as a graph edge whenever the
    // worker node exists. The client node always exists when this is not
    // empty.
    absl::flat_hash_set<ConnectionKey> attached;
    // Connections whose client node did not exist when they were added, or was
    // removed since. They are never reflected in the graph and are never moved
    // to `attached` (if a node is later created for the client, new connections
    // will be added instead). They are only kept for bookkeeping, so that
    // RemoveConnection() can still verify that removal notifications match a
    // known connection.
    absl::flat_hash_set<ConnectionKey> detached;
  };
  using WorkerConnections = absl::flat_hash_map<WorkerId, Connections>;

  // A controllee of a service worker, as reported by content.
  struct ServiceWorkerControllee {
    ConnectionKey connection_key;
    // std::nullopt for a frame controllee until its navigation commits to a
    // RenderFrameHost. Such a controllee has no connection.
    std::optional<ClientId> client_id;
  };

  // The node of a client. Never holds a null pointer.
  using ClientNode = std::variant<FrameNodeImpl*, WorkerNodeImpl*>;

  // Called when `client` connects to `worker`. This can be called multiple
  // times for the same client/worker pair (a frame can be a controllee of the
  // same service worker more than once), but each connection has a distinct
  // `connection_key`. The pair is reflected by a single graph edge,
  // which is added with the first connection if both nodes exist. A connection
  // made while the client node doesn't exist is detached and never reflected.
  void AddConnection(const ClientId& client,
                     const WorkerId& worker,
                     ConnectionKey connection_key);

  // Called when the connection `connection_key` between `client` and `worker`
  // goes away. The graph edge is removed with the last attached connection of
  // the pair. CHECKs that the connection exists.
  void RemoveConnection(const ClientId& client,
                        const WorkerId& worker,
                        ConnectionKey connection_key);

  // Detaches all the connections of `client`, whose node is `client_node`.
  // Must be called before the client node is removed from the graph.
  void DetachClient(const ClientId& client, ClientNode client_node);

  // Adds/removes the graph edges of all the attached connections of the
  // service worker `version_id`, whose node is `worker_node`. Called when it
  // starts/stops running.
  void UpdateServiceWorkerGraphEdges(ServiceWorkerVersionId version_id,
                                     WorkerNodeImpl* worker_node,
                                     bool exists);

  // Returns true if `worker` has any connection, attached or detached.
  bool WorkerHasConnections(const WorkerId& worker) const;

  // Returns true if `worker` is a service worker.
  static bool IsServiceWorker(const WorkerId& worker);

  // Adds or removes the graph edge between `client_node` and `worker_node`.
  static void UpdateGraphEdge(ClientNode client_node,
                              WorkerNodeImpl* worker_node,
                              bool exists);

  // Starts observing the removal of `frame_node`, the frame node of
  // `render_frame_host_id`. A frame node stays observed until it is removed.
  // CHECKs that it wasn't already observed.
  void ObserveFrameNodeRemoval(
      content::GlobalRenderFrameHostId render_frame_host_id,
      FrameNodeImpl* frame_node);

  // Invoked when the frame node of `render_frame_host_id` is about to be
  // removed.
  void OnBeforeFrameNodeRemoved(
      content::GlobalRenderFrameHostId render_frame_host_id,
      FrameNodeImpl* frame_node);

  // Returns the node of `client`, or std::nullopt if it doesn't exist.
  std::optional<ClientNode> FindClientNode(const ClientId& client) const;

  // Returns the node of `client`, which must have attached connections. For
  // frames, this uses `observed_frame_nodes_`, which doesn't depend on the
  // RenderFrameHost being retrievable from its ID, which is not the case for
  // part of its destruction.
  ClientNode GetAttachedClientNode(const ClientId& client) const;

  // Returns the node of `worker`, or nullptr if it doesn't exist. Only a
  // service worker can have connections while its node doesn't exist, as it can
  // stop running while it still has controllees.
  WorkerNodeImpl* GetWorkerNode(const WorkerId& worker) const;

  // Helper functions to retrieve an existing worker node.
  // Return the requested node, or nullptr if no such node registered.
  WorkerNodeImpl* GetDedicatedWorkerNode(
      const blink::DedicatedWorkerToken& dedicated_worker_token) const;
  WorkerNodeImpl* GetSharedWorkerNode(
      const blink::SharedWorkerToken& shared_worker_token) const;
  WorkerNodeImpl* GetServiceWorkerNode(ServiceWorkerVersionId version_id) const;

  SEQUENCE_CHECKER(sequence_checker_);

  // The ID of the BrowserContext who owns the shared worker service.
  const base::UnguessableToken browser_context_id_;

  // Observes the DedicatedWorkerService for this browser context.
  base::ScopedObservation<content::DedicatedWorkerService,
                          content::DedicatedWorkerService::Observer>
      dedicated_worker_service_observation_{this};

  // Observes the SharedWorkerService for this browser context.
  base::ScopedObservation<content::SharedWorkerService,
                          content::SharedWorkerService::Observer>
      shared_worker_service_observation_{this};

  base::ScopedObservation<ServiceWorkerContextAdapter,
                          content::ServiceWorkerContextObserver>
      service_worker_context_adapter_observation_{this};

  // Used to retrieve an existing frame node from its render process ID and
  // frame ID. Also allows to subscribe to a frame's deletion notification.
  const raw_ptr<FrameNodeSource> frame_node_source_;

  // Maps each dedicated worker ID to its worker node.
  absl::flat_hash_map<blink::DedicatedWorkerToken,
                      std::unique_ptr<WorkerNodeImpl>>
      dedicated_worker_nodes_;

  // Maps each shared worker ID to its worker node.
  absl::flat_hash_map<blink::SharedWorkerToken, std::unique_ptr<WorkerNodeImpl>>
      shared_worker_nodes_;

  // Maps each service worker version ID to its worker node.
  absl::flat_hash_map<ServiceWorkerVersionId, std::unique_ptr<WorkerNodeImpl>>
      service_worker_nodes_;

  // Maps service worker tokens to a version ID that can be looked up in
  // `service_worker_nodes_`.
  absl::flat_hash_map<blink::ServiceWorkerToken, ServiceWorkerVersionId>
      service_worker_ids_by_token_ GUARDED_BY_CONTEXT(sequence_checker_);

  // Maps each service worker version to its controllees. This mirrors
  // content's view of the controllees, and is used to find the connections of
  // a service worker when it starts or stops running.
  absl::flat_hash_map<
      ServiceWorkerVersionId,
      absl::flat_hash_map<std::string /*client_uuid*/, ServiceWorkerControllee>>
      service_worker_controllees_ GUARDED_BY_CONTEXT(sequence_checker_);

  // Generates the keys of the service worker connections.
  ConnectionKey::Generator connection_key_generator_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // All the connections between clients and workers.
  absl::flat_hash_map<ClientId, WorkerConnections> connections_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // The frame nodes whose removal is observed. Every frame with an attached
  // connection is in this map. Entries are only removed when the frame node is
  // removed, even if the frame no longer has connections.
  absl::flat_hash_map<content::GlobalRenderFrameHostId, raw_ptr<FrameNodeImpl>>
      observed_frame_nodes_ GUARDED_BY_CONTEXT(sequence_checker_);
};

}  // namespace performance_manager

#endif  // COMPONENTS_PERFORMANCE_MANAGER_WORKER_WATCHER_H_
