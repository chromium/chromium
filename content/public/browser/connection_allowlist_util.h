// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_BROWSER_CONNECTION_ALLOWLIST_UTIL_H_
#define CONTENT_PUBLIC_BROWSER_CONNECTION_ALLOWLIST_UTIL_H_

#include "content/common/content_export.h"

class GURL;

namespace content {

class InitiatorNavigationState;
class RenderFrameHost;

// Returns true if the network request is allowed by the frame's connection
// allowlist.
CONTENT_EXPORT bool FrameConnectionAllowlistAllowsRequestAndReportIfNeeded(
    RenderFrameHost* render_frame_host,
    const GURL& url,
    bool is_redirect);

// Returns true if `url` is allowed by the connection allowlist in
// `initiator_navigation_state` (reporting any violations if the initiator
// document is still alive). Returns true if `initiator_navigation_state` is
// null.
CONTENT_EXPORT bool InitiatorConnectionAllowlistAllowsUrlAndReportIfNeeded(
    const InitiatorNavigationState* initiator_navigation_state,
    const GURL& url);

}  // namespace content

#endif  // CONTENT_PUBLIC_BROWSER_CONNECTION_ALLOWLIST_UTIL_H_
