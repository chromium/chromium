// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_task_permission_request.h"

namespace agents {

AgentTaskPermissionTab::AgentTaskPermissionTab() = default;
AgentTaskPermissionTab::AgentTaskPermissionTab(const AgentTaskPermissionTab&) =
    default;
AgentTaskPermissionTab& AgentTaskPermissionTab::operator=(
    const AgentTaskPermissionTab&) = default;
AgentTaskPermissionTab::AgentTaskPermissionTab(
    AgentTaskPermissionTab&&) noexcept = default;
AgentTaskPermissionTab& AgentTaskPermissionTab::operator=(
    AgentTaskPermissionTab&&) noexcept = default;
AgentTaskPermissionTab::~AgentTaskPermissionTab() = default;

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

AgentTaskPermissionResult::AgentTaskPermissionResult() = default;
AgentTaskPermissionResult::AgentTaskPermissionResult(
    const AgentTaskPermissionResult&) = default;
AgentTaskPermissionResult& AgentTaskPermissionResult::operator=(
    const AgentTaskPermissionResult&) = default;
AgentTaskPermissionResult::AgentTaskPermissionResult(
    AgentTaskPermissionResult&&) noexcept = default;
AgentTaskPermissionResult& AgentTaskPermissionResult::operator=(
    AgentTaskPermissionResult&&) noexcept = default;
AgentTaskPermissionResult::~AgentTaskPermissionResult() = default;

}  // namespace agents
