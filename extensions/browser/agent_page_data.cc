// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/agent_page_data.h"

#include <memory>

#include "base/check_op.h"
#include "base/supports_user_data.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"

namespace extensions {

namespace {

const char kProcessAgentKey[] = "extensions_process_agent";

// The extension that a process has hosted agent pages of. There is only one,
// because isolated panes of different agents never share a process.
struct ProcessAgent : public base::SupportsUserData::Data {
  explicit ProcessAgent(const ExtensionId& extension_id)
      : extension_id(extension_id) {}

  const ExtensionId extension_id;
};

const ProcessAgent* GetProcessAgent(const content::RenderProcessHost& process) {
  return static_cast<const ProcessAgent*>(
      process.GetUserData(&kProcessAgentKey));
}

}  // namespace

AgentPageData::AgentPageData(content::RenderFrameHost* render_frame_host,
                             const ExtensionId& extension_id)
    : DocumentUserData(render_frame_host), extension_id_(extension_id) {
  content::RenderProcessHost& process = *render_frame_host->GetProcess();
  if (const ProcessAgent* agent = GetProcessAgent(process)) {
    CHECK_EQ(agent->extension_id, extension_id);
  } else {
    process.SetUserData(&kProcessAgentKey,
                        std::make_unique<ProcessAgent>(extension_id));
  }
}

AgentPageData::~AgentPageData() = default;

// static
bool AgentPageData::IsAgentPageOf(const content::RenderFrameHost& frame,
                                  const ExtensionId& extension_id) {
  const AgentPageData* data = GetForCurrentDocument(&frame);
  return data && data->extension_id() == extension_id;
}

// static
bool AgentPageData::DidProcessHostAgentPage(
    const content::RenderProcessHost& process,
    const ExtensionId& extension_id) {
  const ProcessAgent* agent = GetProcessAgent(process);
  return agent && agent->extension_id == extension_id;
}

DOCUMENT_USER_DATA_KEY_IMPL(AgentPageData);

}  // namespace extensions
