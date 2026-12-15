// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/frame/display_cutout_client_impl.h"

#include "third_party/blink/public/common/metrics/document_update_reason.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom-blink.h"
#include "third_party/blink/renderer/core/core_probe_sink.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/viewport_data.h"
#include "third_party/blink/renderer/core/html/html_body_element.h"
#include "third_party/blink/renderer/core/inspector/inspector_audits_issue.h"
#include "third_party/blink/renderer/core/inspector/inspector_issue_storage.h"
#include "third_party/blink/renderer/core/inspector/protocol/audits.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/style/computed_style.h"

namespace blink {

namespace {

// Returns true if the document's layout viewport is non-scrollable, i.e. the
// contents fit within the viewport height.
bool IsViewportNonScrollable(const LocalFrame& frame) {
  Document* document = frame.GetDocument();
  if (!document) {
    return true;
  }
  LayoutView* layout_view = document->GetLayoutView();
  if (!layout_view) {
    return true;
  }
  return !layout_view->HasScrollableOverflowY();
}

// Returns true if any paint-visible element intersects the band
// [0, top_inset_px] at the top of the viewport AND is either pinned to the
// top (fixed, or sticky with a top constraint) or the viewport is
// non-scrollable.
bool HasOccludedTopContent(const LocalFrame& frame, int top_inset_px) {
  Document* document = frame.GetDocument();
  if (!document || !document->body()) {
    return false;
  }
  const bool non_scrollable = IsViewportNonScrollable(frame);
  for (Element& element : ElementTraversal::DescendantsOf(*document->body())) {
    const LayoutObject* layout_object = element.GetLayoutObject();
    if (!layout_object) {
      continue;
    }
    const ComputedStyle& style = layout_object->Style();
    if (style.Visibility() != EVisibility::kVisible || style.Opacity() == 0) {
      continue;
    }
    EPosition position = style.GetPosition();
    // Sticky without a top constraint scrolls away with the content.
    const bool is_pinned_to_top =
        position == EPosition::kFixed ||
        (position == EPosition::kSticky && !style.Top().IsAuto());
    if (!is_pinned_to_top && !non_scrollable) {
      continue;
    }
    gfx::Rect rect = layout_object->AbsoluteBoundingBoxRect();
    if (rect.IsEmpty()) {
      continue;
    }
    if (rect.y() < top_inset_px && rect.bottom() > 0) {
      return true;
    }
  }
  return false;
}

// Returns true if the ViewportFitCoverMissingSafeAreaInsetTop issue has
// already been recorded for `frame`'s page, so both the SetSafeArea and
// audits-agent-enable paths skip emitting a duplicate.
bool AlreadyReportedMissingSafeAreaInsetTopIssue(const LocalFrame& frame) {
  Page* page = frame.GetPage();
  if (!page) {
    return false;
  }
  const InspectorIssueStorage& storage = page->GetInspectorIssueStorage();
  for (wtf_size_t i = 0; i < storage.size(); ++i) {
    if (storage.at(i)->getCode() ==
        protocol::Audits::InspectorIssueCodeEnum::
            ViewportFitCoverMissingSafeAreaInsetTopIssue) {
      return true;
    }
  }
  return false;
}

bool ShouldReportMissingSafeAreaInsetTopIssue(
    LocalFrame& frame,
    const gfx::Insets& safe_area,
    DisplayCutoutClientImpl::SafeAreaSource source) {
  if (safe_area.top() <= 0) {
    return false;
  }
  if (!frame.IsOutermostMainFrame()) {
    return false;
  }
  CoreProbeSink* probe_sink = frame.GetProbeSink();
  if (!probe_sink || !probe_sink->HasInspectorAuditsAgents()) {
    return false;
  }
  Document* document = frame.GetDocument();
  if (!document) {
    return false;
  }
  mojom::blink::ViewportFit viewport_fit =
      document->GetViewportData().GetViewportDescription().GetViewportFit();
  if (viewport_fit != mojom::blink::ViewportFit::kCover &&
      viewport_fit != mojom::blink::ViewportFit::kCoverForcedByUserAgent) {
    return false;
  }
  // When DynamicSafeAreaInsetsEnabled is on, env(safe-area-inset-top)
  // resolves to 0 while top browser controls are visible even though the
  // max inset is non-zero; nothing is actually occluded in that case.
  // Emulation overrides bypass Page::SetMaxSafeAreaInsets, so applied
  // insets are not authoritative for that source.
  Page* page = frame.GetPage();
  if (source == DisplayCutoutClientImpl::SafeAreaSource::kBrowser && page &&
      page->GetSettings().GetDynamicSafeAreaInsetsEnabled() &&
      page->AppliedSafeAreaInsets().top() <= 0) {
    return false;
  }
  // The use counter excludes env() usage inside UA shadow trees (e.g. media
  // controls) and covers shadow DOM and pseudo-elements. It is incremented
  // during style recalc, so it must be rechecked after UpdateStyleAndLayout.
  DocumentLoader* loader = document->Loader();
  auto consumes_safe_area_inset_top = [loader]() {
    return loader && loader->GetUseCounter().IsCounted(
                         WebFeature::kCSSEnvironmentVariable_SafeAreaInsetTop);
  };
  if (consumes_safe_area_inset_top()) {
    return false;
  }
  if (AlreadyReportedMissingSafeAreaInsetTopIssue(frame)) {
    return false;
  }
  // HasOccludedTopContent reads layout geometry; ensure it is current.
  document->UpdateStyleAndLayout(DocumentUpdateReason::kInspector);
  if (consumes_safe_area_inset_top()) {
    return false;
  }
  return HasOccludedTopContent(frame, safe_area.top());
}

}  // namespace

DisplayCutoutClientImpl::DisplayCutoutClientImpl(
    LocalFrame* frame,
    mojo::PendingAssociatedReceiver<mojom::blink::DisplayCutoutClient> receiver)
    : frame_(frame),
      receiver_(this, frame->DomWindow()->GetExecutionContext()) {
  receiver_.Bind(std::move(receiver), frame->GetFrameScheduler()->GetTaskRunner(
                                          TaskType::kInternalDefault));
}

void DisplayCutoutClientImpl::BindMojoReceiver(
    LocalFrame* frame,
    mojo::PendingAssociatedReceiver<mojom::blink::DisplayCutoutClient>
        receiver) {
  if (!frame) {
    return;
  }
  MakeGarbageCollected<DisplayCutoutClientImpl>(frame, std::move(receiver));
}

void DisplayCutoutClientImpl::SetSafeArea(const gfx::Insets& safe_area) {
  frame_->GetDocument()->GetPage()->SetMaxSafeAreaInsets(frame_, safe_area);
  MaybeReportMissingSafeAreaInsetTopIssue(frame_, safe_area);
}

// static
void DisplayCutoutClientImpl::MaybeReportMissingSafeAreaInsetTopIssue(
    LocalFrame* frame,
    const gfx::Insets& safe_area,
    SafeAreaSource source) {
  if (!frame) {
    return;
  }
  if (ShouldReportMissingSafeAreaInsetTopIssue(*frame, safe_area, source)) {
    AuditsIssue::ReportViewportFitCoverMissingSafeAreaInsetTopIssue(frame);
  }
}

void DisplayCutoutClientImpl::Trace(Visitor* visitor) const {
  visitor->Trace(frame_);
  visitor->Trace(receiver_);
}

}  // namespace blink
