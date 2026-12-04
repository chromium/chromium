// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/page_capture_utils.h"

#include <optional>

#include "base/memory/weak_ptr.h"
#include "chrome/browser/actor/tool_result_data.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "content/public/browser/page.h"
#include "content/public/browser/web_contents.h"

namespace actor {

namespace {

mojom::ActionResultCode ToActionResultCode(
    page_content_annotations::FetchPageContextError error) {
  using page_content_annotations::FetchPageContextError;
  switch (error) {
    case FetchPageContextError::kWebContentsWentAway:
      return mojom::ActionResultCode::kTabWentAway;
    case FetchPageContextError::kWebContentsChanged:
      return mojom::ActionResultCode::kScreenshotCapturePageChanged;
    case FetchPageContextError::kPageContextNotEligible:
      return mojom::ActionResultCode::kScreenshotCapturePageNotEligible;
    case FetchPageContextError::kUnknown:
      return mojom::ActionResultCode::kScreenshotCaptureFailed;
  }
}

}  // namespace

std::optional<mojom::ActionResultCode> CheckCaptureTargetPage(
    const ActorSurfaceHandle& actor_surface_handle,
    const base::WeakPtr<content::Page>& target_page) {
  ActorSurface* actor_surface = actor_surface_handle.Get();
  if (!actor_surface || !actor_surface->GetWebContents()) {
    return mojom::ActionResultCode::kTabWentAway;
  }
  content::WebContents* web_contents = actor_surface->GetWebContents();
  if (web_contents->IsCrashed()) {
    return mojom::ActionResultCode::kRendererCrashed;
  }
  if (!target_page || &*target_page != &web_contents->GetPrimaryPage()) {
    return mojom::ActionResultCode::kScreenshotCapturePageChanged;
  }
  return std::nullopt;
}

ToolError ToToolError(
    const page_content_annotations::FetchPageContextErrorDetails& error) {
  return ToolError(ToActionResultCode(error.error_code), error.message);
}

}  // namespace actor
