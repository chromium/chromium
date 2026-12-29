// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/agent_page_data.h"

namespace extensions {

AgentPageData::AgentPageData(content::RenderFrameHost* render_frame_host,
                             const ExtensionId& extension_id)
    : DocumentUserData(render_frame_host), extension_id_(extension_id) {}

AgentPageData::~AgentPageData() = default;

DOCUMENT_USER_DATA_KEY_IMPL(AgentPageData);

}  // namespace extensions
