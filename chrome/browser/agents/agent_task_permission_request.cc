// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_task_permission_request.h"

namespace agents {

AgentTaskPermissionRequest::AgentTaskPermissionRequest() = default;
AgentTaskPermissionRequest::AgentTaskPermissionRequest(
    const AgentTaskPermissionRequest&) = default;
AgentTaskPermissionRequest& AgentTaskPermissionRequest::operator=(
    const AgentTaskPermissionRequest&) = default;
AgentTaskPermissionRequest::AgentTaskPermissionRequest(
    AgentTaskPermissionRequest&&) noexcept = default;
AgentTaskPermissionRequest& AgentTaskPermissionRequest::operator=(
    AgentTaskPermissionRequest&&) noexcept = default;
AgentTaskPermissionRequest::~AgentTaskPermissionRequest() = default;

}  // namespace agents
