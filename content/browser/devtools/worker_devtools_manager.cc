// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/devtools/worker_devtools_manager.h"

#include "base/metrics/histogram_functions.h"
#include "content/browser/devtools/dedicated_worker_devtools_agent_host.h"
#include "content/browser/devtools/devtools_instrumentation.h"
#include "content/browser/devtools/render_frame_devtools_agent_host.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/worker_host/dedicated_worker_host.h"
#include "content/public/browser/browser_thread.h"

namespace content {

// static
WorkerDevToolsManager& WorkerDevToolsManager::GetInstance() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  return *base::Singleton<WorkerDevToolsManager>::get();
}

WorkerDevToolsManager::WorkerDevToolsManager() = default;
WorkerDevToolsManager::~WorkerDevToolsManager() = default;

DedicatedWorkerDevToolsAgentHost* WorkerDevToolsManager::GetDevToolsHost(
    const DedicatedWorkerHost* host) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  auto it = hosts_.find(host);
  return it == hosts_.end() ? nullptr : it->second.get();
}

DedicatedWorkerDevToolsAgentHost*
WorkerDevToolsManager::GetDevToolsHostFromToken(
    const base::UnguessableToken& token) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  for (const auto& it : hosts_) {
    if (it.second->devtools_worker_token() == token) {
      return it.second.get();
    }
  }

  return nullptr;
}

void WorkerDevToolsManager::WorkerCreated(
    const DedicatedWorkerHost* host,
    int process_id,
    const GlobalRenderFrameHostId& ancestor_render_frame_host_id,
    const DedicatedWorkerHost* parent_worker_host,
    scoped_refptr<DevToolsThrottleHandle> throttle_handle) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  CHECK(!hosts_.contains(host), base::NotFatalUntil::M159);

  auto* rfh = RenderFrameHostImpl::FromID(ancestor_render_frame_host_id);
  std::string parent_frame_id =
      rfh ? rfh->GetDevToolsFrameToken().ToString() : std::string();
  // The ID of the agent host of a dedicated worker is the DevTools token that
  // the browser makes for the worker. The renderer does not choose it.
  std::string parent_id;
  DedicatedWorkerDevToolsAgentHost* parent_worker_agent_host =
      parent_worker_host ? GetDevToolsHost(parent_worker_host) : nullptr;
  if (parent_worker_host) {
    if (parent_worker_agent_host) {
      parent_id = parent_worker_agent_host->GetId();
    }
  } else {
    auto* frame_devtools_host =
        rfh ? RenderFrameDevToolsAgentHost::GetFor(rfh) : nullptr;
    if (frame_devtools_host) {
      parent_id = frame_devtools_host->GetId();
    }
  }
  auto agent_host = base::MakeRefCounted<DedicatedWorkerDevToolsAgentHost>(
      host, process_id,
      /*url=*/GURL(), /*name=*/"", host->GetDevToolsToken().value(), parent_id,
      parent_frame_id,
      /*destroyed_callback=*/base::DoNothing());
  hosts_[host] = agent_host;
  base::UmaHistogramCounts1000("Worker.DevTools.AgentHost.Size", hosts_.size());

  devtools_instrumentation::ThrottleWorkerMainScriptFetch(
      agent_host.get(), parent_worker_agent_host, ancestor_render_frame_host_id,
      std::move(throttle_handle));
}

void WorkerDevToolsManager::WorkerDestroyed(const DedicatedWorkerHost* host) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  // If the worker thread in the renderer has never establiashed a mojo
  // connection to the DedicatedWorkerDevToolsAgentHost we need to
  // explicitly run disconnect.
  // Generally, the host should be there except for unit tests.
  auto it = hosts_.find(host);
  if (it == hosts_.end()) {
    return;
  }
  it->second->WorkerHostDestroyed();
  it->second->DisconnectIfNotCreated();
  hosts_.erase(it);
}

void WorkerDevToolsManager::AddAllAgentHosts(DevToolsAgentHost::List* result) {
  for (const auto& it : hosts_) {
    result->push_back(it.second);
  }
}

}  // namespace content
