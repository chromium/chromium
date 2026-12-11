// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/feedback/report_unsafe_site/report_unsafe_site_handler.h"

#include "base/strings/utf_string_conversions.h"
#include "components/safe_browsing/buildflags.h"
#include "components/url_formatter/elide_url.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/gfx/geometry/rect.h"

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
#include "components/safe_browsing/content/browser/client_side_detection/client_side_detection_host.h"
#include "components/safe_browsing/content/browser/safe_browsing_tab_observer.h"

namespace {
safe_browsing::ClientSideDetectionHost* GetClientSideDetectionHost(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return nullptr;
  }

  auto* observer =
      safe_browsing::SafeBrowsingTabObserver::FromWebContents(web_contents);
  if (!observer) {
    return nullptr;
  }
  return observer->client_side_detection_host();
}

}  // anonymous namespace
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)

ReportUnsafeSitePageHandler::ReportUnsafeSitePageHandler(
    base::WeakPtr<TopChromeWebUIController::Embedder> embedder,
    base::WeakPtr<content::WebContents> triggering_web_contents,
    base::WeakPtr<views::Widget> dialog,
    std::unique_ptr<feedback::ScreenshotTaker> screenshot_taker,
    base::OnceClosure show_toast_callback,
    mojo::PendingReceiver<feedback::report_unsafe_site::mojom::PageHandler>
        receiver)
    : embedder_(embedder),
      triggering_web_contents_(triggering_web_contents),
      dialog_(dialog),
      screenshot_taker_(std::move(screenshot_taker)),
      show_toast_callback_(std::move(show_toast_callback)),
      receiver_(this, std::move(receiver)) {}

ReportUnsafeSitePageHandler::~ReportUnsafeSitePageHandler() = default;

void ReportUnsafeSitePageHandler::ShowUi() {
  if (embedder_) {
    embedder_->ShowUI();
  }
}

void ReportUnsafeSitePageHandler::GetTriggeringPageInfo(
    GetTriggeringPageInfoCallback callback) {
  if (!triggering_web_contents_ || !screenshot_taker_) {
    std::move(callback).Run("", GURL());
    return;
  }

  page_url_ = triggering_web_contents_->GetLastCommittedURL();
  if (!page_url_.is_valid()) {
    std::move(callback).Run("", GURL());
    return;
  }

  screenshot_taker_->SetCallback(
      base::BindOnce(&ReportUnsafeSitePageHandler::OnGotScreenshot,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void ReportUnsafeSitePageHandler::SendReport(bool include_screenshot,
                                             SendReportCallback callback) {
  was_report_button_clicked_ = true;

  // Dialog is tab modal and thus should close if the underlying page navigates
  // while the dialog is shown.
  if (!page_url_.is_valid() ||
      page_url_ != triggering_web_contents_->GetLastCommittedURL()) {
    std::move(callback).Run();
    return;
  }
#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  auto* client_side_detection_host =
      GetClientSideDetectionHost(triggering_web_contents_.get());
  if (!client_side_detection_host) {
    std::move(callback).Run();
    return;
  }
  if (!include_screenshot) {
    screenshot_ = SkBitmap();
  }
  client_side_detection_host->ReportUnsafeSite(screenshot_,
                                               std::move(callback));
#else
  // Not expected to be reached: FeedbackUI only serves the report-unsafe-site
  // page when ReportUnsafeSiteDialog::IsEnabled() is true, which never happens
  // without Safe Browsing. The callback still runs because a renderer can make
  // this call regardless.
  std::move(callback).Run();
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)
}

void ReportUnsafeSitePageHandler::CloseDialog() {
  if (!dialog_) {
    return;
  }

  if (was_report_button_clicked_ && show_toast_callback_) {
    std::move(show_toast_callback_).Run();
  }

  dialog_->CloseWithReason(
      was_report_button_clicked_
          ? views::Widget::ClosedReason::kAcceptButtonClicked
          : views::Widget::ClosedReason::kCancelButtonClicked);
}

void ReportUnsafeSitePageHandler::OnGotScreenshot(
    base::OnceCallback<void(const std::string&, const GURL&)> callback,
    const SkBitmap& screenshot) {
  screenshot_ = screenshot;

  std::string formatted_origin =
      base::UTF16ToUTF8(url_formatter::FormatUrlForSecurityDisplay(page_url_));
  GURL screenshot_data_uri(webui::GetBitmapDataUrl(screenshot));
  std::move(callback).Run(formatted_origin, screenshot_data_uri);
}
