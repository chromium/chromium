// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PERFORMANCE_MANAGER_PUBLIC_EXTENSION_MESSAGING_PRIORITY_POLICY_H_
#define CHROME_BROWSER_PERFORMANCE_MANAGER_PUBLIC_EXTENSION_MESSAGING_PRIORITY_POLICY_H_

#include "extensions/common/extension_id.h"

namespace base {
class UnguessableToken;
}  // namespace base

namespace content {
struct GlobalRenderFrameHostToken;
}  // namespace content

namespace performance_manager::priority {

// Notifies Performance Manager that `source_frame_token` opened a channel or
// sent a message to `target_extension_id`'s service worker in
// `target_browser_context_id`. No-op when
// `features::kExtensionMessagingPriorityVoter` is disabled or Performance
// Manager is unavailable. Must be called on the UI thread.
void OnFrameMessagedExtensionServiceWorker(
    const content::GlobalRenderFrameHostToken& source_frame_token,
    const base::UnguessableToken& target_browser_context_id,
    const extensions::ExtensionId& target_extension_id);

}  // namespace performance_manager::priority

#endif  // CHROME_BROWSER_PERFORMANCE_MANAGER_PUBLIC_EXTENSION_MESSAGING_PRIORITY_POLICY_H_
