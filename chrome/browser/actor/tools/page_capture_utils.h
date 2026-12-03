// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_PAGE_CAPTURE_UTILS_H_
#define CHROME_BROWSER_ACTOR_TOOLS_PAGE_CAPTURE_UTILS_H_

#include <optional>

#include "base/memory/weak_ptr.h"
#include "components/actor/public/mojom/actor_types.mojom-forward.h"

namespace content {
class Page;
}  // namespace content

namespace page_content_annotations {
struct FetchPageContextErrorDetails;
}  // namespace page_content_annotations

namespace actor {

class ActorSurfaceHandle;
struct ToolError;

// Helpers for the tools that capture a tab's page, `GetScreenshotTool` and
// `GetPointerTool`.

// Returns the code to fail with if the tab of `actor_surface_handle` is gone
// or has crashed, or no longer shows `target_page`.
std::optional<mojom::ActionResultCode> CheckCaptureTargetPage(
    const ActorSurfaceHandle& actor_surface_handle,
    const base::WeakPtr<content::Page>& target_page);

// Returns the error that a capture whose page context fetch failed with
// `error` is reported with.
ToolError ToToolError(
    const page_content_annotations::FetchPageContextErrorDetails& error);

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_PAGE_CAPTURE_UTILS_H_
