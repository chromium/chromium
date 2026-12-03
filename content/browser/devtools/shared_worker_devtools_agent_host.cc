// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/devtools/shared_worker_devtools_agent_host.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/json/json_writer.h"
#include "content/browser/devtools/devtools_renderer_channel.h"
#include "content/browser/devtools/devtools_session.h"
#include "content/browser/devtools/protocol/fetch_handler.h"
#include "content/browser/devtools/protocol/inspector_handler.h"
#include "content/browser/devtools/protocol/io_handler.h"
#include "content/browser/devtools/protocol/network_handler.h"
#include "content/browser/devtools/protocol/protocol.h"
#include "content/browser/devtools/protocol/schema_handler.h"
#include "content/browser/devtools/protocol/storage_handler.h"
#include "content/browser/devtools/protocol/target_handler.h"
#include "content/browser/devtools/shared_worker_devtools_manager.h"
#include "content/browser/storage_partition_impl.h"
#include "content/browser/worker_host/shared_worker_host.h"
#include "content/browser/worker_host/shared_worker_service_impl.h"
#include "content/common/features.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/devtools_agent_host_client.h"
#include "content/public/browser/render_process_host.h"
#include "net/cookies/site_for_cookies.h"
#include "third_party/blink/public/mojom/devtools/devtools_agent.mojom.h"

namespace content {

namespace {

base::WeakPtr<StoragePartitionImpl> GetStoragePartitionWeakPtr(
    SharedWorkerHost* worker_host) {
  auto* partition = static_cast<StoragePartitionImpl*>(
      worker_host->GetProcessHost()->GetStoragePartition());
  return partition ? partition->GetWeakPtr() : nullptr;
}

}  // namespace

// static
SharedWorkerDevToolsAgentHost* SharedWorkerDevToolsAgentHost::GetFor(
    SharedWorkerHost* worker_host) {
  return SharedWorkerDevToolsManager::GetInstance()->GetDevToolsHost(
      worker_host);
}

SharedWorkerDevToolsAgentHost::SharedWorkerDevToolsAgentHost(
    SharedWorkerHost* worker_host,
    const base::UnguessableToken& devtools_worker_token)
    : DevToolsAgentHostImpl(devtools_worker_token.ToString()),
      auto_attacher_(std::make_unique<protocol::RendererAutoAttacherBase>(
          GetRendererChannel())),
      state_(WORKER_NOT_READY),
      worker_host_(worker_host),
      devtools_worker_token_(devtools_worker_token),
      instance_(worker_host->instance()),
      browser_context_token_(
          worker_host->GetProcessHost()->GetBrowserContext()->UniqueToken()),
      storage_partition_(GetStoragePartitionWeakPtr(worker_host)) {
  // Let the renderer channel know the process before the renderer is bound, so
  // that handlers of sessions attached before WorkerReadyForInspection() can
  // resolve the storage partition and browser context.
  GetRendererChannel()->SetRenderer(
      mojo::NullRemote(), mojo::NullReceiver(),
      worker_host->GetProcessHost()->GetDeprecatedID());
  NotifyCreated();
}

SharedWorkerDevToolsAgentHost::~SharedWorkerDevToolsAgentHost() {
  SharedWorkerDevToolsManager::GetInstance()->AgentHostDestroyed(this);
}

BrowserContext* SharedWorkerDevToolsAgentHost::GetBrowserContext() {
  if (!worker_host_)
    return nullptr;
  return worker_host_->GetProcessHost()->GetBrowserContext();
}

std::string SharedWorkerDevToolsAgentHost::GetType() {
  return kTypeSharedWorker;
}

std::string SharedWorkerDevToolsAgentHost::GetTitle() {
  return instance_.name();
}

std::string SharedWorkerDevToolsAgentHost::GetDescription() {
  if (!instance_.extended_lifetime()) {
    return std::string();
  }

  base::DictValue description;
  description.Set("extendedLifetime", true);
  return base::WriteJson(description).value_or("");
}

GURL SharedWorkerDevToolsAgentHost::GetURL() {
  return instance_.url();
}

blink::StorageKey SharedWorkerDevToolsAgentHost::GetStorageKey() const {
  return worker_host_ ? worker_host_->GetWorkerStorageKey()
                      : instance_.worker_storage_key();
}

bool SharedWorkerDevToolsAgentHost::Activate() {
  return false;
}

void SharedWorkerDevToolsAgentHost::Reload() {
}

bool SharedWorkerDevToolsAgentHost::Close() {
  if (worker_host_)
    worker_host_->Destruct();
  return true;
}

bool SharedWorkerDevToolsAgentHost::AttachSession(DevToolsSession* session) {
  if (!session->GetClient()->MayAttachToWorker(this)) {
    return false;
  }
  session->CreateAndAddHandler<protocol::IOHandler>(GetIOContext());
  session->CreateAndAddHandler<protocol::InspectorHandler>();
  session->CreateAndAddHandler<protocol::NetworkHandler>(
      GetId(), devtools_worker_token_, GetIOContext(), session,
      session->GetClient());
  // TODO(crbug.com/40154954): support pushing updated loader factories down to
  // renderer.
  session->CreateAndAddHandler<protocol::FetchHandler>(
      GetIOContext(), session->GetRootSession()->GetClient(),
      base::BindRepeating([](base::OnceClosure cb) { std::move(cb).Run(); }));
  session->CreateAndAddHandler<protocol::SchemaHandler>();
  session->CreateAndAddHandler<protocol::StorageHandler>(this,
                                                         session->GetClient());
  session->CreateAndAddHandler<protocol::TargetHandler>(
      protocol::TargetHandler::AccessMode::kAutoAttachOnly, GetId(),
      auto_attacher_.get(), session);
  return true;
}

void SharedWorkerDevToolsAgentHost::DetachSession(DevToolsSession* session) {
  // Destroying session automatically detaches in renderer.
}

bool SharedWorkerDevToolsAgentHost::Matches(SharedWorkerHost* worker_host) {
  return browser_context_token_ == worker_host->GetProcessHost()
                                       ->GetBrowserContext()
                                       ->UniqueToken() &&
         GetStoragePartition() ==
             worker_host->GetProcessHost()->GetStoragePartition() &&
         instance_.Matches(worker_host->instance().url(),
                           worker_host->instance().name(),
                           worker_host->instance().creator_storage_key(),
                           worker_host->instance().same_site_cookies());
}

void SharedWorkerDevToolsAgentHost::WorkerReadyForInspection(
    mojo::PendingRemote<blink::mojom::DevToolsAgent> agent_remote,
    mojo::PendingReceiver<blink::mojom::DevToolsAgentHost>
        agent_host_receiver) {
  CHECK_EQ(WORKER_NOT_READY, state_, base::NotFatalUntil::M159);
  CHECK(worker_host_, base::NotFatalUntil::M159);
  state_ = WORKER_READY;
  pending_agent_remote_ = std::move(agent_remote);
  pending_agent_host_receiver_ = std::move(agent_host_receiver);
  UpdateRendererChannel(IsAttached() ||
                        !base::FeatureList::IsEnabled(
                            ::features::kSharedWorkerDevToolsWorkerReadyCheck));
  for (auto* inspector : protocol::InspectorHandler::ForAgentHost(this)) {
    inspector->TargetReloadedAfterCrash();
  }
}

void SharedWorkerDevToolsAgentHost::WorkerRestarted(
    SharedWorkerHost* worker_host) {
  CHECK_EQ(WORKER_TERMINATED, state_, base::NotFatalUntil::M159);
  CHECK(!worker_host_, base::NotFatalUntil::M159);
  state_ = WORKER_NOT_READY;
  worker_host_ = worker_host;
  storage_partition_ = GetStoragePartitionWeakPtr(worker_host);
  scoped_refptr<SharedWorkerDevToolsAgentHost> retain_this(this);
  std::vector<DevToolsSession*> restricted_sessions;
  for (DevToolsSession* session : sessions()) {
    if (!session->GetClient()->MayAttachToWorker(this)) {
      restricted_sessions.push_back(session);
    }
  }
  if (!restricted_sessions.empty()) {
    ForceDetachRestrictedSessions(restricted_sessions);
  }

  // The restarted worker may live in another process (and storage partition).
  GetRendererChannel()->SetRenderer(
      mojo::NullRemote(), mojo::NullReceiver(),
      worker_host->GetProcessHost()->GetDeprecatedID());
}

void SharedWorkerDevToolsAgentHost::WorkerDestroyed() {
  CHECK_NE(WORKER_TERMINATED, state_, base::NotFatalUntil::M159);
  CHECK(worker_host_, base::NotFatalUntil::M159);
  state_ = WORKER_TERMINATED;
  for (auto* inspector : protocol::InspectorHandler::ForAgentHost(this)) {
    inspector->TargetCrashed();
  }
  worker_host_ = nullptr;
  pending_agent_remote_.reset();
  pending_agent_host_receiver_.reset();
  GetRendererChannel()->SetRenderer(mojo::NullRemote(), mojo::NullReceiver(),
                                    ChildProcessHost::kInvalidUniqueID);
}

void SharedWorkerDevToolsAgentHost::UpdateRendererChannel(bool force) {
  if (state_ != WORKER_READY) {
    return;
  }

  // This function can be called multiple times for each DevTools attachment/
  // detachment. We only want to bind the renderer-provided pipes during the
  // very first attachment. Since the pipes are consumed (moved) during binding,
  // we use `pending_agent_remote_.is_valid()` to detect if this is the first
  // attachment. Subsequent calls will see an invalid remote and correctly skip
  // this block.
  if (force && pending_agent_remote_.is_valid()) {
    // Both pipes are provided as a pair and we only bind them once.
    CHECK(pending_agent_host_receiver_.is_valid());
    GetRendererChannel()->SetRenderer(
        std::move(pending_agent_remote_),
        std::move(pending_agent_host_receiver_),
        worker_host_->GetProcessHost()->GetDeprecatedID());
  }
}

DevToolsAgentHostImpl::NetworkLoaderFactoryParamsAndInfo
SharedWorkerDevToolsAgentHost::CreateNetworkFactoryParamsForDevTools() {
  // TODO(crbug.com/573936235): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(worker_host_);
  if (!worker_host_->started()) {
    return {};
  }
  return {GetStorageKey().origin(),
          worker_host_->RequiresCrossSiteRequestForCookies()
              ? net::SiteForCookies()
              : GetStorageKey().ToNetSiteForCookies(),
          worker_host_->CreateNetworkFactoryParamsForSubresources()};
}

RenderProcessHost* SharedWorkerDevToolsAgentHost::GetProcessHost() {
  // `worker_host_` is nullptr while in `WORKER_TERMINATED` state.
  return worker_host_ ? worker_host_->GetProcessHost() : nullptr;
}

StoragePartition* SharedWorkerDevToolsAgentHost::GetStoragePartition() {
  return storage_partition_.get();
}

protocol::TargetAutoAttacher* SharedWorkerDevToolsAgentHost::auto_attacher() {
  return auto_attacher_.get();
}

}  // namespace content
