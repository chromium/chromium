// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/password_change/annotated_page_content_capturer_impl.h"

#include <string>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "chrome/browser/password_manager/password_change/features.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"

namespace {

// Parameters for retrying capturing annotated page content during automated
// password change if capturing failed for some reason.
// `kCapturePageContentDelay` is the delay between consecutive attempts.
constexpr base::TimeDelta kCapturePageContentDelay = base::Milliseconds(500);
constexpr int kCapturePageContentRetryCount = 3;

void RedactIframesInNode(optimization_guide::proto::ContentNode& node) {
  if (node.has_content_attributes() &&
      (node.content_attributes().attribute_type() ==
           optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME ||
       node.content_attributes().has_iframe_data())) {
    node.clear_children_nodes();
    optimization_guide::proto::IframeData* iframe_data =
        node.mutable_content_attributes()->mutable_iframe_data();
    if (!iframe_data->has_redacted_frame_metadata()) {
      // Reuse `REASON_CROSS_ORIGIN` since `RedactedFrameMetadata::Reason` has
      // no generic subframe redaction reason.
      iframe_data->mutable_redacted_frame_metadata()->set_reason(
          optimization_guide::proto::IframeData::RedactedFrameMetadata::
              REASON_CROSS_ORIGIN);
    }
    return;
  }

  for (optimization_guide::proto::ContentNode& child :
       *node.mutable_children_nodes()) {
    RedactIframesInNode(child);
  }
}

// Redacts all iframe subtrees (including same-origin ones) and any
// `popup_window` not opened by the primary main frame when `redact_subframes`
// is true and `kPasswordChangeRedactSubframes` is enabled.
//
// `ButtonClickHelper` sends raw process-local DOMNodeIds to the primary main
// frame. A same-site cross-origin subframe isolated in its own renderer
// process (e.g. via Origin-Agent-Cluster) has an independent DOMNodeId counter
// that can collide with main-frame nodes. Because `AnnotatedPageContent` does
// not carry process or local-root isolation metadata, redacting all iframes is
// a simple fail-closed guard.
optimization_guide::AIPageContentResultOrError MaybeRedactSubframes(
    AnnotatedPageContentCapturer::RedactSubframes redact_subframes,
    optimization_guide::AIPageContentResultOrError result) {
  if (!redact_subframes.value() || !result.has_value() ||
      !base::FeatureList::IsEnabled(
          password_change::features::kPasswordChangeRedactSubframes)) {
    return result;
  }

  optimization_guide::proto::AnnotatedPageContent& proto = result->proto;
  if (proto.has_root_node()) {
    RedactIframesInNode(*proto.mutable_root_node());
  }

  if (proto.has_popup_window()) {
    // Unlike iframes, `popup_window` directly carries `opener_document_id`, so
    // we can keep main-frame popups (e.g. `<select>` menus, which live in the
    // primary main frame's renderer process and cannot contain iframes) while
    // failing closed for subframe popups or missing tokens.
    const std::string& main_frame_token =
        proto.main_frame_data().document_identifier().serialized_token();
    const std::string& opener_token =
        proto.popup_window().opener_document_id().serialized_token();
    if (main_frame_token.empty() || opener_token != main_frame_token) {
      proto.clear_popup_window();
    }
  }
  return result;
}

optimization_guide::AIPageContentResultOrError LogPageContentCaptureMetrics(
    base::TimeTicks start_time,
    optimization_guide::AIPageContentResultOrError result) {
  base::UmaHistogramMediumTimes(
      "PasswordManager.PasswordChange.PageContentCaptureDuration",
      base::TimeTicks::Now() - start_time);
  base::UmaHistogramBoolean(
      "PasswordManager.PasswordChange.PageContentCaptureResult",
      result.has_value());
  return result;
}

}  // namespace

AnnotatedPageContentCapturerImpl::AnnotatedPageContentCapturerImpl(
    content::WebContents* web_contents,
    Options options,
    optimization_guide::OnAIPageContentDone callback,
    AnnotatedPageContentCapturer::GetAIPageContentFunction get_page_content)
    : content::WebContentsObserver(web_contents),
      options_(std::move(options)),
      callback_(
          base::BindOnce(&LogPageContentCaptureMetrics, base::TimeTicks::Now())
              .Then(base::BindOnce(&MaybeRedactSubframes,
                                   options_.redact_subframes))
              .Then(std::move(callback))),
      get_page_content_(std::move(get_page_content)) {
  CHECK(web_contents);
  if (!web_contents->IsLoading()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&AnnotatedPageContentCapturerImpl::StartCapture,
                       weak_ptr_factory_.GetWeakPtr()));
  }
}

AnnotatedPageContentCapturerImpl::~AnnotatedPageContentCapturerImpl() = default;

void AnnotatedPageContentCapturerImpl::DidStopLoading() {
  // Nobody is waiting for another capture once the result was delivered or
  // dropped because the WebContents went away.
  if (!callback_ || !web_contents() || web_contents()->IsLoading()) {
    return;
  }
  weak_ptr_factory_.InvalidateWeakPtrs();
  StartCapture();
}

void AnnotatedPageContentCapturerImpl::WebContentsDestroyed() {
  CancelCapture();
}

void AnnotatedPageContentCapturerImpl::CancelCapture() {
  weak_ptr_factory_.InvalidateWeakPtrs();
  callback_.Reset();
}

void AnnotatedPageContentCapturerImpl::CapturePageContent(
    optimization_guide::AIPageContentResultOrError result) {
  if (!web_contents()) {
    CancelCapture();
    return;
  }
  if (result.has_value() || retry_count_ >= kCapturePageContentRetryCount) {
    if (callback_) {
      std::move(callback_).Run(std::move(result));
    }
    return;
  }

  retry_count_++;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&AnnotatedPageContentCapturerImpl::StartCapture,
                     weak_ptr_factory_.GetWeakPtr()),
      kCapturePageContentDelay);
}

void AnnotatedPageContentCapturerImpl::StartCapture() {
  if (!web_contents()) {
    CancelCapture();
    return;
  }
  if (!callback_ || web_contents()->IsLoading()) {
    return;
  }
  get_page_content_.Run(
      web_contents(), options_.page_content_options->Clone(),
      base::BindOnce(&AnnotatedPageContentCapturerImpl::CapturePageContent,
                     weak_ptr_factory_.GetWeakPtr()));
}
