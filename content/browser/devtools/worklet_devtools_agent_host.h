// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_DEVTOOLS_WORKLET_DEVTOOLS_AGENT_HOST_H_
#define CONTENT_BROWSER_DEVTOOLS_WORKLET_DEVTOOLS_AGENT_HOST_H_

#include "content/browser/devtools/worker_or_worklet_devtools_agent_host.h"
#include "content/common/content_export.h"

namespace content {

class CONTENT_EXPORT WorkletDevToolsAgentHost final
    : public WorkerOrWorkletDevToolsAgentHost {
 public:
  WorkletDevToolsAgentHost(
      int process_id,
      const GURL& url,
      const std::string& name,
      const base::UnguessableToken& devtools_worker_token,
      const std::string& parent_id,
      const std::string& parent_frame_id,
      base::OnceCallback<void(DevToolsAgentHostImpl*)> destroyed_callback);

 private:
  ~WorkletDevToolsAgentHost() override;

  // DevToolsAgentHost overrides
  std::string GetType() override;

  // WorkerOrWorkletDevToolsAgentHost overrides
  std::string GetParentFrameIdForPreservedNetworkConditions() override;

  // DevToolsAgentHostImpl overrides
  bool AttachSession(DevToolsSession* session) override;

  const std::string parent_frame_id_;
};

}  // namespace content

#endif  // CONTENT_BROWSER_DEVTOOLS_WORKLET_DEVTOOLS_AGENT_HOST_H_
