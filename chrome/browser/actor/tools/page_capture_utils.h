// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_PAGE_CAPTURE_UTILS_H_
#define CHROME_BROWSER_ACTOR_TOOLS_PAGE_CAPTURE_UTILS_H_

#include <stdint.h>

#include <memory>
#include <optional>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "base/types/expected.h"
#include "components/actor/public/mojom/actor_types.mojom-forward.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"

namespace content {
class Page;
}  // namespace content

namespace page_content_annotations {
struct FetchPageContextErrorDetails;
struct FetchPageContextOptions;
struct FetchPageContextResult;
}  // namespace page_content_annotations

namespace actor {

class ActorSurfaceHandle;
struct ToolError;

// Helpers for the tools that capture a tab's page, `GetScreenshotTool` and
// `GetPointerTool`.

// Viewport screenshot and page content from one `PageContextFetcher` capture,
// unpacked together so callers fail closed when either is missing.
struct CapturedViewport {
  CapturedViewport();
  CapturedViewport(const CapturedViewport&) = delete;
  CapturedViewport& operator=(const CapturedViewport&) = delete;
  CapturedViewport(CapturedViewport&&) noexcept;
  CapturedViewport& operator=(CapturedViewport&&) noexcept;
  ~CapturedViewport();

  // Viewport JPEG at its natural device-pixel resolution.
  std::vector<uint8_t> screenshot;
  optimization_guide::proto::AnnotatedPageContent page_content;
  std::optional<optimization_guide::proto::ScreenshotInfo> screenshot_info;
};

// Returns the code to fail with if the tab of `actor_surface_handle` is gone
// or has crashed, or no longer shows `target_page`.
std::optional<mojom::ActionResultCode> CheckCaptureTargetPage(
    const ActorSurfaceHandle& actor_surface_handle,
    const base::WeakPtr<content::Page>& target_page);

// Returns the error that a capture whose page context fetch failed with
// `error` is reported with.
ToolError ToToolError(
    const page_content_annotations::FetchPageContextErrorDetails& error);

// Configures `options` to capture an unscaled viewport screenshot together with
// actionable `AnnotatedPageContent`, so both share the same device-pixel
// coordinate space for `PaintOverCrossOriginFrames()`.
void ConfigureViewportCaptureOptions(
    page_content_annotations::FetchPageContextOptions& options);

// Unpacks `fetch_result` into a `CapturedViewport`, failing closed with a
// `ToolError` if either the screenshot or `AnnotatedPageContent` is missing.
base::expected<CapturedViewport, ToolError> ExtractCapturedViewport(
    base::expected<
        std::unique_ptr<page_content_annotations::FetchPageContextResult>,
        page_content_annotations::FetchPageContextErrorDetails> fetch_result);

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_PAGE_CAPTURE_UTILS_H_
