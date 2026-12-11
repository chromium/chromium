// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/reader_mode/model/reader_mode_distiller_viewer.h"

#import <string>
#import <utility>

#import "base/base64.h"
#import "base/functional/bind.h"
#import "base/rand_util.h"
#import "base/strings/utf_string_conversions.h"
#import "components/web_distiller/core/distilled_page_prefs.h"
#import "components/web_distiller/core/distiller.h"
#import "components/web_distiller/core/proto/distilled_article.pb.h"
#import "components/web_distiller/core/viewer.h"
#import "components/web_distiller/core/web_distiller_request_view_base.h"
#import "ios/chrome/browser/web_distiller/model/distiller_service.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"

ReaderModeDistillerViewer::ReaderModeDistillerViewer(
    web::WebState* web_state,
    DistillerService* distiller_service,
    std::unique_ptr<web_distiller::DistillerPage> page,
    const GURL& url,
    DistillationFinishedCallback callback)
    : web_distiller::WebDistillerRequestViewBase(
          distiller_service->GetDistilledPagePrefs()),
      url_(url),
      csp_nonce_(base::Base64Encode(base::RandBytesAsVector(16))),
      callback_(std::move(callback)),
      waiting_for_page_ready_(true),
      web_state_(web_state) {
  DCHECK(url.is_valid());

  observation_.Observe(distilled_page_prefs_);

  SendCommonJavaScript();
  distiller_service->DistillPage(
      url, std::move(page),
      base::BindOnce(&ReaderModeDistillerViewer::OnDistillerFinished,
                     weak_ptr_factory_.GetWeakPtr()));
}

ReaderModeDistillerViewer::~ReaderModeDistillerViewer() {}

void ReaderModeDistillerViewer::OnDistillerFinished(
    std::unique_ptr<web_distiller::DistilledArticleProto> distilled_article,
    web_distiller::DistillationParseResult /*result*/) {
  OnArticleReady(distilled_article.get());
}

void ReaderModeDistillerViewer::OnArticleReady(
    const web_distiller::DistilledArticleProto* article_proto) {
  DCHECK(!callback_.is_null());
  WebDistillerRequestViewBase::OnArticleReady(article_proto);
  // Copy member arguments and update member state before invoking `callback_`,
  // since running `callback_` may synchronously destroy `this`.
  const GURL url = url_;
  bool is_empty = article_proto->pages_size() == 0 ||
                  article_proto->pages(0).html().empty();
  if (!is_empty) {
    const std::string csp_nonce = csp_nonce_;
    const std::string html = web_distiller::viewer::GetArticleTemplateHtml(
        distilled_page_prefs_->GetTheme(),
        distilled_page_prefs_->GetFontFamily(), csp_nonce);
    std::string html_and_script(html);
    html_and_script +=
        "<script nonce=\"" + csp_nonce + "\">" + buffer_ + "</script>";
    buffer_.clear();
    waiting_for_page_ready_ = false;
    std::move(callback_).Run(url, html_and_script, article_proto->title(),
                             csp_nonce);
  } else {
    std::move(callback_).Run(url, std::string(), std::string(), std::string());
  }
}

void ReaderModeDistillerViewer::SendJavaScript(const std::string& buffer) {
  if (waiting_for_page_ready_) {
    buffer_ += buffer;
  } else {
    DCHECK(buffer_.empty());
    RunIsolatedJavaScript(buffer);
  }
}

void ReaderModeDistillerViewer::RunIsolatedJavaScript(
    const std::string& script) {
  if (!web_state_) {
    return;
  }
  web::WebFramesManager* web_frames_manager =
      web_state_->GetWebFramesManager(web::ContentWorld::kPageContentWorld);
  web::WebFrame* main_frame = web_frames_manager->GetMainWebFrame();
  if (!main_frame) {
    return;
  }
  main_frame->ExecuteJavaScript(base::UTF8ToUTF16(script));
}
