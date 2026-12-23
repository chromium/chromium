// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_AGENT_PROVIDER_CONTROLLER_H_
#define CHROME_BROWSER_TTC_CORE_AGENT_PROVIDER_CONTROLLER_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "components/ttc/app/public/tool_types.h"

class Profile;

namespace agent_provider {
struct TaskRecord;
}  // namespace agent_provider

namespace ttc {

// Manages the `delegate_task` tool definition, session-scoped `agent_id`
// handle mapping, and in-flight delegation state for a session.
class AgentProviderController {
 public:
  static constexpr char kDelegateTaskToolName[] = "delegate_task";

  explicit AgentProviderController(Profile& profile);
  AgentProviderController(const AgentProviderController&) = delete;
  AgentProviderController& operator=(const AgentProviderController&) = delete;
  ~AgentProviderController();

  // Returns the `delegate_task` tool definition if at least one
  // `chrome.agentProvider` extension is registered, updating
  // `session_agent_ids_` with any newly seen extensions.
  std::optional<ToolDefinition> MaybeBuildToolDefinition();

  // Validates arguments and dispatches a `delegate_task` call via
  // `AgentProviderService`.
  void DelegateTask(const base::DictValue& arguments,
                    ToolResponseCallback callback);

 private:
  void OnTaskSettled(uint64_t seq, const agent_provider::TaskRecord& record);
  void OnTaskTimeout(uint64_t seq);

  const raw_ref<Profile> profile_;

  // TODO(crbug.com/594010661): Temporarily owns the delegation timeout and
  // sequence counter until AgentProviderService supports task timeouts and
  // cancellation.
  uint64_t task_seq_ = 0;
  ToolResponseCallback task_callback_;
  base::OneShotTimer task_timeout_;

  // Maps 1-based model-facing `agent_id` handles (`index + 1`) to extension
  // IDs for this session. Handles never shift if extensions load or unload.
  std::vector<std::string> session_agent_ids_;

  base::WeakPtrFactory<AgentProviderController> weak_factory_{this};
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_AGENT_PROVIDER_CONTROLLER_H_
