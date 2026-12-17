// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/devtools/worklet_devtools_agent_host.h"

#include "content/browser/devtools/devtools_session.h"
#include "content/browser/devtools/protocol/network_handler.h"
#include "content/public/browser/devtools_agent_host_client.h"

namespace content {

WorkletDevToolsAgentHost::WorkletDevToolsAgentHost(
    int process_id,
    const GURL& url,
    const std::string& name,
    const base::UnguessableToken& devtools_worker_token,
    const std::string& parent_id,
    const std::string& parent_frame_id,
    base::OnceCallback<void(DevToolsAgentHostImpl*)> destroyed_callback)
    : WorkerOrWorkletDevToolsAgentHost(process_id,
                                       url,
                                       name,
                                       devtools_worker_token,
                                       parent_id,
                                       std::move(destroyed_callback)),
      parent_frame_id_(parent_frame_id) {
  NotifyCreated();
}

WorkletDevToolsAgentHost::~WorkletDevToolsAgentHost() = default;

std::string WorkletDevToolsAgentHost::GetType() {
  return kTypeWorklet;
}

std::string
WorkletDevToolsAgentHost::GetParentFrameIdForPreservedNetworkConditions() {
  return parent_frame_id_;
}

bool WorkletDevToolsAgentHost::AttachSession(DevToolsSession* session) {
  if (!session->GetClient()->MayAttachToWorker(this)) {
    return false;
  }
  ClearPreservedNetworkConditionsForRootSession(session->GetRootSession());
  session->CreateAndAddHandler<protocol::NetworkHandler>(
      GetId(), devtools_worker_token(), GetIOContext(), session,
      session->GetClient());
  return true;
}

}  // namespace content
