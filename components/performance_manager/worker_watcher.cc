// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/performance_manager/worker_watcher.h"

#include <algorithm>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/notreached.h"
#include "components/performance_manager/frame_node_source.h"
#include "components/performance_manager/graph/frame_node_impl.h"
#include "components/performance_manager/graph/worker_node_impl.h"
#include "components/performance_manager/performance_manager_impl.h"
#include "components/performance_manager/render_process_user_data.h"
#include "content/public/browser/render_process_host.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace performance_manager {

namespace {

// Retrieves the process node associated with the `render_process_id`.
ProcessNodeImpl* GetProcessNode(content::ChildProcessId render_process_id) {
  auto* render_process_host =
      content::RenderProcessHost::FromID(render_process_id);
  DCHECK(render_process_host);

  auto* render_process_user_data =
      RenderProcessUserData::GetForRenderProcessHost(render_process_host);
  DCHECK(render_process_user_data);

  return render_process_user_data->process_node();
}

}  // namespace

WorkerWatcher::WorkerWatcher(
    const base::UnguessableToken& browser_context_id,
    content::DedicatedWorkerService* dedicated_worker_service,
    content::SharedWorkerService* shared_worker_service,
    ServiceWorkerContextAdapter* service_worker_context_adapter,
    FrameNodeSource* frame_node_source)
    : browser_context_id_(browser_context_id),
      frame_node_source_(frame_node_source) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(dedicated_worker_service);
  DCHECK(shared_worker_service);
  DCHECK(service_worker_context_adapter);
  DCHECK(frame_node_source_);

  dedicated_worker_service_observation_.Observe(dedicated_worker_service);
  shared_worker_service_observation_.Observe(shared_worker_service);
  service_worker_context_adapter_observation_.Observe(
      service_worker_context_adapter);
}

WorkerWatcher::Connections::Connections() = default;
WorkerWatcher::Connections::Connections(const Connections&) = default;
WorkerWatcher::Connections::Connections(Connections&&) = default;
WorkerWatcher::Connections& WorkerWatcher::Connections::operator=(
    const Connections&) = default;
WorkerWatcher::Connections& WorkerWatcher::Connections::operator=(
    Connections&&) = default;
WorkerWatcher::Connections::~Connections() = default;

WorkerWatcher::~WorkerWatcher() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(connections_.empty());
  CHECK(service_worker_controllees_.empty());
  CHECK(observed_frame_nodes_.empty());
  CHECK(dedicated_worker_nodes_.empty());
  CHECK(!dedicated_worker_service_observation_.IsObserving());
  CHECK(shared_worker_nodes_.empty());
  CHECK(!shared_worker_service_observation_.IsObserving());
  CHECK(service_worker_nodes_.empty());
  CHECK(service_worker_ids_by_token_.empty());
  CHECK(!service_worker_context_adapter_observation_.IsObserving());
}

void WorkerWatcher::TearDown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // First remove all the graph edges between clients and workers.
  for (const auto& [client, worker_connections] : connections_) {
    for (const auto& [worker, connections] : worker_connections) {
      if (connections.attached.empty()) {
        continue;
      }
      WorkerNodeImpl* worker_node = GetWorkerNode(worker);
      CHECK(worker_node || IsServiceWorker(worker));
      if (worker_node) {
        UpdateGraphEdge(GetAttachedClientNode(client), worker_node,
                        /*exists=*/false);
      }
    }
  }
  connections_.clear();
  service_worker_controllees_.clear();

  for (const auto& [render_frame_host_id, frame_node] : observed_frame_nodes_) {
    frame_node_source_->UnsubscribeFromFrameNode(render_frame_host_id);
  }
  observed_frame_nodes_.clear();

  // Then clean all the worker nodes.
  std::vector<std::unique_ptr<NodeBase>> nodes;
  nodes.reserve(dedicated_worker_nodes_.size() + shared_worker_nodes_.size() +
                service_worker_nodes_.size());

  for (auto& node : dedicated_worker_nodes_) {
    nodes.push_back(std::move(node.second));
  }
  dedicated_worker_nodes_.clear();

  for (auto& node : shared_worker_nodes_) {
    nodes.push_back(std::move(node.second));
  }
  shared_worker_nodes_.clear();

  for (auto& node : service_worker_nodes_) {
    nodes.push_back(std::move(node.second));
  }
  service_worker_nodes_.clear();
  service_worker_ids_by_token_.clear();

  PerformanceManagerImpl::BatchDeleteNodes(std::move(nodes));

  DCHECK(dedicated_worker_service_observation_.IsObserving());
  dedicated_worker_service_observation_.Reset();
  DCHECK(shared_worker_service_observation_.IsObserving());
  shared_worker_service_observation_.Reset();
  DCHECK(service_worker_context_adapter_observation_.IsObserving());
  service_worker_context_adapter_observation_.Reset();
}

void WorkerWatcher::OnWorkerCreated(
    const blink::DedicatedWorkerToken& dedicated_worker_token,
    content::ChildProcessId worker_process_id,
    const url::Origin& security_origin,
    content::DedicatedWorkerCreator creator) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  auto worker_node = PerformanceManagerImpl::CreateWorkerNode(
      browser_context_id_, WorkerNode::WorkerType::kDedicated,
      GetProcessNode(worker_process_id), dedicated_worker_token,
      security_origin);
  bool inserted = dedicated_worker_nodes_
                      .emplace(dedicated_worker_token, std::move(worker_node))
                      .second;
  DCHECK(inserted);

  AddConnection(
      std::visit([](const auto& id) { return ClientId(id); }, creator),
      dedicated_worker_token, kSingleConnectionKey);
}

void WorkerWatcher::OnBeforeWorkerDestroyed(
    const blink::DedicatedWorkerToken& dedicated_worker_token,
    content::DedicatedWorkerCreator creator) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  auto it = dedicated_worker_nodes_.find(dedicated_worker_token);
  CHECK(it != dedicated_worker_nodes_.end());

  // This worker may itself be the client of other workers.
  DetachClient(dedicated_worker_token, it->second.get());

  // Remove the connection from the creator, which is the only client of a
  // dedicated worker.
  RemoveConnection(
      std::visit([](const auto& id) { return ClientId(id); }, creator),
      dedicated_worker_token, kSingleConnectionKey);
  DCHECK(!WorkerHasConnections(dedicated_worker_token));

  PerformanceManagerImpl::DeleteNode(std::move(it->second));
  dedicated_worker_nodes_.erase(it);
}

void WorkerWatcher::OnFinalResponseURLDetermined(
    const blink::DedicatedWorkerToken& dedicated_worker_token,
    const GURL& url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  GetDedicatedWorkerNode(dedicated_worker_token)
      ->OnFinalResponseURLDetermined(url);
}

void WorkerWatcher::OnWorkerCreated(
    const blink::SharedWorkerToken& shared_worker_token,
    content::ChildProcessId worker_process_id,
    const url::Origin& security_origin,
    const base::UnguessableToken& /* dev_tools_token */) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  auto worker_node = PerformanceManagerImpl::CreateWorkerNode(
      browser_context_id_, WorkerNode::WorkerType::kShared,
      GetProcessNode(worker_process_id), shared_worker_token, security_origin);

  bool inserted =
      shared_worker_nodes_.emplace(shared_worker_token, std::move(worker_node))
          .second;
  DCHECK(inserted);
}

void WorkerWatcher::OnBeforeWorkerDestroyed(
    const blink::SharedWorkerToken& shared_worker_token) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  auto it = shared_worker_nodes_.find(shared_worker_token);
  CHECK(it != shared_worker_nodes_.end());

  // This worker may itself be the client of other workers.
  DetachClient(shared_worker_token, it->second.get());

  // All the clients of this worker were removed before this notification.
  DCHECK(!WorkerHasConnections(shared_worker_token));

  PerformanceManagerImpl::DeleteNode(std::move(it->second));
  shared_worker_nodes_.erase(it);
}

void WorkerWatcher::OnFinalResponseURLDetermined(
    const blink::SharedWorkerToken& shared_worker_token,
    const GURL& url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  GetSharedWorkerNode(shared_worker_token)->OnFinalResponseURLDetermined(url);
}

void WorkerWatcher::OnClientAdded(
    const blink::SharedWorkerToken& shared_worker_token,
    content::GlobalRenderFrameHostId render_frame_host_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  AddConnection(render_frame_host_id, shared_worker_token,
                kSingleConnectionKey);
}

void WorkerWatcher::OnClientRemoved(
    const blink::SharedWorkerToken& shared_worker_token,
    content::GlobalRenderFrameHostId render_frame_host_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  RemoveConnection(render_frame_host_id, shared_worker_token,
                   kSingleConnectionKey);
}

void WorkerWatcher::OnVersionStartedRunning(
    int64_t version_id,
    const content::ServiceWorkerRunningInfo& running_info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  const auto& [it, node_inserted] = service_worker_nodes_.emplace(
      ServiceWorkerVersionId(version_id),
      PerformanceManagerImpl::CreateWorkerNode(
          browser_context_id_, WorkerNode::WorkerType::kService,
          GetProcessNode(running_info.render_process_id), running_info.token,
          running_info.key.origin()));
  DCHECK(node_inserted);
  WorkerNodeImpl* worker_node = it->second.get();

  const auto& [_, token_inserted] = service_worker_ids_by_token_.emplace(
      running_info.token, ServiceWorkerVersionId(version_id));
  CHECK(token_inserted);

  // Add the graph edges of the clients that connected while the worker wasn't
  // running.
  UpdateServiceWorkerGraphEdges(ServiceWorkerVersionId(version_id), worker_node,
                                /*exists=*/true);

  // Unlike other workers, the service worker script url is already set when its
  // added to the graph.
  worker_node->OnFinalResponseURLDetermined(running_info.script_url);
}

void WorkerWatcher::OnVersionStoppedRunning(int64_t version_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  auto it = service_worker_nodes_.find(ServiceWorkerVersionId(version_id));
  CHECK(it != service_worker_nodes_.end());

  // Remove the graph edges of the worker's clients. Unlike dedicated and shared
  // workers, a service worker can still have connections when its node is
  // deleted: the node only exists while the worker is running, whereas
  // controllees are still tracked by content and may be removed later via
  // OnControlleeRemoved(). Their connections are kept so the graph edges are
  // added again if the worker restarts.
  UpdateServiceWorkerGraphEdges(ServiceWorkerVersionId(version_id),
                                it->second.get(),
                                /*exists=*/false);

  const size_t erased = service_worker_ids_by_token_.erase(
      it->second->GetWorkerToken().GetAs<blink::ServiceWorkerToken>());
  CHECK_EQ(erased, 1u);

  PerformanceManagerImpl::DeleteNode(std::move(it->second));
  service_worker_nodes_.erase(it);
}

void WorkerWatcher::OnControlleeAdded(
    int64_t version_id,
    const std::string& client_uuid,
    const content::ServiceWorkerClientInfo& client_info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // For frame clients, it is necessary to wait until the navigation has
  // committed to a RenderFrameHost. See OnControlleeNavigationCommitted().
  std::optional<ClientId> client;
  if (!std::holds_alternative<content::GlobalRenderFrameHostId>(client_info)) {
    client = client_info;
  }

  const ConnectionKey connection_key =
      connection_key_generator_.GenerateNextId();
  // Note: the [] operator is intentionally used to default construct the
  // controllees of this version if needed, as it may already have others.
  bool inserted =
      service_worker_controllees_[ServiceWorkerVersionId(version_id)]
          .emplace(client_uuid, ServiceWorkerControllee{connection_key, client})
          .second;
  CHECK(inserted);

  if (client) {
    AddConnection(*client, ServiceWorkerVersionId(version_id), connection_key);
  }
}

void WorkerWatcher::OnControlleeRemoved(int64_t version_id,
                                        const std::string& client_uuid) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  auto it =
      service_worker_controllees_.find(ServiceWorkerVersionId(version_id));
  CHECK(it != service_worker_controllees_.end());
  auto& controllees = it->second;

  auto controllee_it = controllees.find(client_uuid);
  CHECK(controllee_it != controllees.end());
  const ServiceWorkerControllee controllee = controllee_it->second;

  controllees.erase(controllee_it);
  if (controllees.empty()) {
    service_worker_controllees_.erase(it);
  }

  // Nothing else to do for a frame controllee whose navigation never committed.
  if (controllee.client_id) {
    RemoveConnection(*controllee.client_id, ServiceWorkerVersionId(version_id),
                     controllee.connection_key);
  }
}

void WorkerWatcher::OnControlleeNavigationCommitted(
    int64_t version_id,
    const std::string& client_uuid,
    content::GlobalRenderFrameHostId render_frame_host_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  auto it =
      service_worker_controllees_.find(ServiceWorkerVersionId(version_id));
  CHECK(it != service_worker_controllees_.end());

  auto controllee_it = it->second.find(client_uuid);
  CHECK(controllee_it != it->second.end());
  ServiceWorkerControllee& controllee = controllee_it->second;
  CHECK(!controllee.client_id.has_value());
  controllee.client_id = render_frame_host_id;

  AddConnection(render_frame_host_id, ServiceWorkerVersionId(version_id),
                controllee.connection_key);
}

WorkerNodeImpl* WorkerWatcher::FindWorkerNodeForToken(
    const blink::WorkerToken& token) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (token.Is<blink::DedicatedWorkerToken>()) {
    return GetDedicatedWorkerNode(token.GetAs<blink::DedicatedWorkerToken>());
  }
  if (token.Is<blink::SharedWorkerToken>()) {
    return GetSharedWorkerNode(token.GetAs<blink::SharedWorkerToken>());
  }
  if (token.Is<blink::ServiceWorkerToken>()) {
    // Service workers are keyed by version ID, not token.
    const auto it = service_worker_ids_by_token_.find(
        token.GetAs<blink::ServiceWorkerToken>());
    if (it == service_worker_ids_by_token_.end()) {
      return nullptr;
    }
    // at() asserts that the id is in `service_worker_nodes_`.
    return service_worker_nodes_.at(it->second).get();
  }
  NOTREACHED();
}

void WorkerWatcher::AddConnection(const ClientId& client,
                                  const WorkerId& worker,
                                  ConnectionKey connection_key) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Note: the [] operator is intentionally used to default construct the
  // entries if needed, as the client may already have connections to this
  // worker or to other workers.
  Connections& connections = connections_[client][worker];

  const std::optional<ClientNode> client_node = FindClientNode(client);
  if (!client_node) {
    CHECK(!connections.attached.contains(connection_key));
    const bool inserted = connections.detached.insert(connection_key).second;
    CHECK(inserted);
    return;
  }

  // The first attached connection of a frame starts observing its removal.
  // This isn't needed for workers, as their removal is already observed.
  const auto* render_frame_host_id =
      std::get_if<content::GlobalRenderFrameHostId>(&client);
  if (render_frame_host_id &&
      !observed_frame_nodes_.contains(*render_frame_host_id)) {
    ObserveFrameNodeRemoval(*render_frame_host_id,
                            std::get<FrameNodeImpl*>(*client_node));
  }

  CHECK(!connections.detached.contains(connection_key));
  const bool inserted = connections.attached.insert(connection_key).second;
  CHECK(inserted);

  // Add the graph edge only for the first attached connection of the pair.
  if (connections.attached.size() == 1u) {
    WorkerNodeImpl* worker_node = GetWorkerNode(worker);
    CHECK(worker_node || IsServiceWorker(worker));
    if (worker_node) {
      UpdateGraphEdge(*client_node, worker_node, /*exists=*/true);
    }
  }
}

void WorkerWatcher::RemoveConnection(const ClientId& client,
                                     const WorkerId& worker,
                                     ConnectionKey connection_key) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  auto client_it = connections_.find(client);
  CHECK(client_it != connections_.end());
  WorkerConnections& worker_connections = client_it->second;

  auto worker_it = worker_connections.find(worker);
  CHECK(worker_it != worker_connections.end());
  Connections& connections = worker_it->second;

  const bool was_attached = connections.attached.erase(connection_key) == 1u;
  if (was_attached) {
    // Remove the graph edge only for the last attached connection of the pair.
    if (connections.attached.empty()) {
      // If the worker node doesn't exist, there is no graph edge: it was
      // removed when the worker stopped, or never added.
      WorkerNodeImpl* worker_node = GetWorkerNode(worker);
      CHECK(worker_node || IsServiceWorker(worker));
      if (worker_node) {
        UpdateGraphEdge(GetAttachedClientNode(client), worker_node,
                        /*exists=*/false);
      }
    }
  } else {
    const size_t removed = connections.detached.erase(connection_key);
    CHECK_EQ(removed, 1u);
  }

  if (connections.attached.empty() && connections.detached.empty()) {
    worker_connections.erase(worker_it);
  }

  if (worker_connections.empty()) {
    connections_.erase(client_it);
  }
}

void WorkerWatcher::DetachClient(const ClientId& client,
                                 ClientNode client_node) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  auto client_it = connections_.find(client);
  if (client_it == connections_.end()) {
    return;
  }

  for (auto& [worker, connections] : client_it->second) {
    if (connections.attached.empty()) {
      continue;
    }
    // Remove the graph edge, as the client node is about to be removed.
    WorkerNodeImpl* worker_node = GetWorkerNode(worker);
    CHECK(worker_node || IsServiceWorker(worker));
    if (worker_node) {
      UpdateGraphEdge(client_node, worker_node, /*exists=*/false);
    }
    // Move all the attached connections to the detached set.
    connections.detached.merge(connections.attached);
    CHECK(connections.attached.empty());
  }
}

void WorkerWatcher::UpdateServiceWorkerGraphEdges(
    ServiceWorkerVersionId version_id,
    WorkerNodeImpl* worker_node,
    bool exists) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(worker_node);

  auto it = service_worker_controllees_.find(version_id);
  if (it == service_worker_controllees_.end()) {
    return;
  }

  // A client can be a controllee of the same service worker more than once,
  // but there is a single graph edge.
  absl::flat_hash_set<ClientId> clients;
  for (const auto& [client_uuid, controllee] : it->second) {
    if (controllee.client_id) {
      clients.insert(*controllee.client_id);
    }
  }

  const WorkerId worker = version_id;
  for (const ClientId& client : clients) {
    auto client_it = connections_.find(client);
    CHECK(client_it != connections_.end());
    auto worker_it = client_it->second.find(worker);
    CHECK(worker_it != client_it->second.end());

    if (!worker_it->second.attached.empty()) {
      UpdateGraphEdge(GetAttachedClientNode(client), worker_node, exists);
    }
  }
}

bool WorkerWatcher::WorkerHasConnections(const WorkerId& worker) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  return std::ranges::any_of(connections_, [&worker](const auto& entry) {
    return entry.second.contains(worker);
  });
}

// static
bool WorkerWatcher::IsServiceWorker(const WorkerId& worker) {
  return std::holds_alternative<ServiceWorkerVersionId>(worker);
}

// static
void WorkerWatcher::UpdateGraphEdge(ClientNode client_node,
                                    WorkerNodeImpl* worker_node,
                                    bool exists) {
  CHECK(worker_node);
  std::visit(absl::Overload(
                 [&](FrameNodeImpl* frame_node) {
                   if (exists) {
                     worker_node->AddClientFrame(frame_node);
                   } else {
                     worker_node->RemoveClientFrame(frame_node);
                   }
                 },
                 [&](WorkerNodeImpl* client_worker_node) {
                   if (exists) {
                     worker_node->AddClientWorker(client_worker_node);
                   } else {
                     worker_node->RemoveClientWorker(client_worker_node);
                   }
                 }),
             client_node);
}

void WorkerWatcher::ObserveFrameNodeRemoval(
    content::GlobalRenderFrameHostId render_frame_host_id,
    FrameNodeImpl* frame_node) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(frame_node);

  const bool inserted =
      observed_frame_nodes_.emplace(render_frame_host_id, frame_node).second;
  CHECK(inserted);

  frame_node_source_->SubscribeToFrameNode(
      render_frame_host_id,
      base::BindOnce(&WorkerWatcher::OnBeforeFrameNodeRemoved,
                     base::Unretained(this), render_frame_host_id));
}

void WorkerWatcher::OnBeforeFrameNodeRemoved(
    content::GlobalRenderFrameHostId render_frame_host_id,
    FrameNodeImpl* frame_node) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // The connections of this frame are kept until they are removed, since their
  // removal is still expected. They are never attached again, even if a new
  // frame node is later created for the same RenderFrameHost, which happens
  // when a crashed RenderFrameHost is reused (see
  // RenderFrameHostManager::InitializeMainRenderFrameForImmediateUse()): they
  // belong to the document that was hosted by the removed frame node, while the
  // new document's connections are added separately.
  DetachClient(render_frame_host_id, frame_node);

  auto it = observed_frame_nodes_.find(render_frame_host_id);
  CHECK(it != observed_frame_nodes_.end());
  CHECK_EQ(it->second, frame_node);
  observed_frame_nodes_.erase(it);
}

std::optional<WorkerWatcher::ClientNode> WorkerWatcher::FindClientNode(
    const ClientId& client) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  const ClientNode client_node = std::visit(
      absl::Overload(
          [this](const content::GlobalRenderFrameHostId& render_frame_host_id)
              -> ClientNode {
            return frame_node_source_->GetFrameNode(render_frame_host_id);
          },
          [this](const blink::DedicatedWorkerToken& dedicated_worker_token)
              -> ClientNode {
            return GetDedicatedWorkerNode(dedicated_worker_token);
          },
          [this](const blink::SharedWorkerToken& shared_worker_token)
              -> ClientNode {
            return GetSharedWorkerNode(shared_worker_token);
          }),
      client);

  if (std::visit([](auto* node) { return !node; }, client_node)) {
    return std::nullopt;
  }
  return client_node;
}

WorkerWatcher::ClientNode WorkerWatcher::GetAttachedClientNode(
    const ClientId& client) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  return std::visit(
      absl::Overload(
          [this](const content::GlobalRenderFrameHostId& render_frame_host_id)
              -> ClientNode {
            DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
            auto it = observed_frame_nodes_.find(render_frame_host_id);
            CHECK(it != observed_frame_nodes_.end());
            return it->second.get();
          },
          [this](const blink::DedicatedWorkerToken& dedicated_worker_token)
              -> ClientNode {
            WorkerNodeImpl* worker_node =
                GetDedicatedWorkerNode(dedicated_worker_token);
            CHECK(worker_node);
            return worker_node;
          },
          [this](const blink::SharedWorkerToken& shared_worker_token)
              -> ClientNode {
            WorkerNodeImpl* worker_node =
                GetSharedWorkerNode(shared_worker_token);
            CHECK(worker_node);
            return worker_node;
          }),
      client);
}

WorkerNodeImpl* WorkerWatcher::GetWorkerNode(const WorkerId& worker) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  return std::visit(
      absl::Overload(
          [this](const blink::DedicatedWorkerToken& dedicated_worker_token) {
            return GetDedicatedWorkerNode(dedicated_worker_token);
          },
          [this](const blink::SharedWorkerToken& shared_worker_token) {
            return GetSharedWorkerNode(shared_worker_token);
          },
          [this](const ServiceWorkerVersionId& version_id) {
            return GetServiceWorkerNode(version_id);
          }),
      worker);
}

WorkerNodeImpl* WorkerWatcher::GetDedicatedWorkerNode(
    const blink::DedicatedWorkerToken& dedicated_worker_token) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  auto it = dedicated_worker_nodes_.find(dedicated_worker_token);
  if (it == dedicated_worker_nodes_.end()) {
    return nullptr;
  }

  return it->second.get();
}

WorkerNodeImpl* WorkerWatcher::GetSharedWorkerNode(
    const blink::SharedWorkerToken& shared_worker_token) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  auto it = shared_worker_nodes_.find(shared_worker_token);
  if (it == shared_worker_nodes_.end()) {
    return nullptr;
  }

  return it->second.get();
}

WorkerNodeImpl* WorkerWatcher::GetServiceWorkerNode(
    ServiceWorkerVersionId version_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  auto it = service_worker_nodes_.find(version_id);
  if (it == service_worker_nodes_.end()) {
    return nullptr;
  }

  return it->second.get();
}

}  // namespace performance_manager
