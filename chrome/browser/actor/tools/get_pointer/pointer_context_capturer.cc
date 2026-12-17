// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/get_pointer/pointer_context_capturer.h"

#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/tool_result_data.h"
#include "chrome/browser/actor/tools/page_capture_utils.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/page_content_annotations/content/page_context_fetcher_options.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"

namespace actor {

namespace {

using mojom::ActionResultCode;

PointerContextCapturer::Result Failure(ActionResultCode code,
                                       std::string message) {
  return base::unexpected(ToolError(code, std::move(message)));
}

}  // namespace

PointerContextCapturer::PointerContextCapturer(base::TimeDelta timeout)
    : timeout_(timeout) {}

PointerContextCapturer::~PointerContextCapturer() = default;

void PointerContextCapturer::Capture(content::WebContents* web_contents,
                                     Callback callback) {
  CHECK(!callback_);
  content::RenderWidgetHostView* view = web_contents->GetRenderWidgetHostView();
  if (!view || web_contents->IsCrashed()) {
    std::move(callback).Run(Failure(
        web_contents->IsCrashed() ? ActionResultCode::kRendererCrashed
                                  : ActionResultCode::kScreenshotCaptureFailed,
        "The page has no view to capture"));
    return;
  }
  callback_ = std::move(callback);

  page_content_annotations::FetchPageContextOptions options;
  ConfigureViewportCaptureOptions(options);
  fetcher_ = std::make_unique<page_content_annotations::PageContextFetcher>(
      /*get_screenshot_service_callback=*/base::NullCallback(),
      /*progress_listener=*/nullptr,
      /*fetch_pdf_content_callback=*/base::NullCallback());
  timer_.Start(FROM_HERE, timeout_, this, &PointerContextCapturer::OnTimeout);
  fetcher_->FetchStart(
      *web_contents, options,
      base::BindOnce(&PointerContextCapturer::OnFetched,
                     weak_factory_.GetWeakPtr(), view->GetDeviceScaleFactor()));
}

void PointerContextCapturer::OnFetched(
    float scale_factor,
    page_content_annotations::FetchPageContextResultCallbackArg fetch_result) {
  timer_.Stop();
  fetcher_.reset();
  std::move(callback_).Run(
      ExtractCapturedViewport(std::move(fetch_result))
          .transform([scale_factor](CapturedViewport viewport) {
            return PointerContext{
                .screenshot = std::move(viewport.screenshot),
                .scale_factor = scale_factor,
                .page_content = std::move(viewport.page_content),
                .screenshot_info = std::move(viewport.screenshot_info)};
          }));
}

void PointerContextCapturer::OnTimeout() {
  // Destroying the fetcher makes it report an error; ignore it.
  weak_factory_.InvalidateWeakPtrs();
  fetcher_.reset();
  std::move(callback_).Run(
      Failure(ActionResultCode::kToolTimeout, "Timed out capturing the page"));
}

}  // namespace actor
