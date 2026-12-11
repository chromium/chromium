// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/canvas/html_canvas_accessibility_manager.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/safe_conversions.h"
#include "base/time/time.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/space_split_string.h"
#include "third_party/blink/renderer/core/html/canvas/html_canvas_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "ui/accessibility/accessibility_features.h"

namespace blink {

namespace {

bool SufficientlyOverlapping(const gfx::RectF& a, const gfx::RectF& b) {
  gfx::RectF intersection = gfx::IntersectRects(a, b);
  if (intersection.IsEmpty()) {
    return false;
  }
  float intersection_area = intersection.size().GetArea();
  float a_area = a.size().GetArea();
  float b_area = b.size().GetArea();
  CHECK_GT(a_area, 0);
  CHECK_GT(b_area, 0);
  return (intersection_area / a_area >
          HTMLCanvasAccessibilityManager::kSufficientlyOverlappingThreshold) ||
         (intersection_area / b_area >
          HTMLCanvasAccessibilityManager::kSufficientlyOverlappingThreshold);
}

bool HasApplicationAncestor(const HTMLCanvasElement& canvas_element) {
  // Walk light/shadow host ancestors rather than FlatTreeTraversal so
  // synchronous calls during DOM mutations never hit dirty slot assertions.
  for (const Element* ancestor = canvas_element.ParentOrShadowHostElement();
       ancestor; ancestor = ancestor->ParentOrShadowHostElement()) {
    const AtomicString& role =
        ancestor->FastGetAttribute(html_names::kRoleAttr);
    if (role.empty()) {
      continue;
    }
    SpaceSplitString roles(role);
    for (const AtomicString& token : roles) {
      if (EqualIgnoringAsciiCase(token, "application")) {
        return true;
      }
    }
  }
  return false;
}

}  // namespace

HTMLCanvasAccessibilityManager::HTMLCanvasAccessibilityManager(
    scoped_refptr<base::SingleThreadTaskRunner> task_runner,
    std::optional<bool> is_ignored,
    HTMLCanvasElement* canvas_element)
    : is_ignored_(is_ignored),
      uma_timer_(task_runner, this, &HTMLCanvasAccessibilityManager::RecordUma),
      annotation_timer_(std::move(task_runner),
                        this,
                        &HTMLCanvasAccessibilityManager::TriggerAnnotation),
      canvas_element_(canvas_element) {
  if (is_ignored_.has_value()) {
    OnUpdate();
  }
}

void HTMLCanvasAccessibilityManager::SetIsIgnored(bool is_ignored) {
  if (is_ignored_ == is_ignored) {
    return;
  }
  is_ignored_ = is_ignored;
  OnUpdate();
}

HTMLCanvasAccessibilityManager::HeuristicResult
HTMLCanvasAccessibilityManager::ComputeHeuristicResult(
    const HTMLCanvasElement& canvas_element,
    bool is_ignored) {
  if (is_ignored) {
    return HeuristicResult::kIsIgnored;
  }

  if (IsTooSmall(canvas_element)) {
    return HeuristicResult::kTooSmall;
  }

  if (canvas_element.IsContentDrawable()) {
    return HeuristicResult::kHasContentDrawable;
  }

  // Child element content (e.g. <button>, <a>, <div>) represents an
  // author-provided accessible fallback structure. Plain child text nodes (e.g.
  // "Browser does not support canvas") are legacy boilerplate and do not
  // disqualify the canvas from automated accessibility support.
  if (ElementTraversal::FirstChild(canvas_element) != nullptr) {
    return HeuristicResult::kHasFallbackContent;
  }

  // Attributes must have non-empty, non-whitespace content to count as author-
  // provided accessibility semantics; frameworks often emit empty attributes
  // like aria-label="" or role="".
  auto HasNonEmptyAttribute = [&](const QualifiedName& attr) {
    return !canvas_element.FastGetAttribute(attr)
                .GetString()
                .ContainsOnlyWhitespaceOrEmpty();
  };
  if (HasNonEmptyAttribute(html_names::kRoleAttr) ||
      HasNonEmptyAttribute(html_names::kAriaLabelAttr) ||
      HasNonEmptyAttribute(html_names::kAriaLabeledbyAttr) ||
      HasNonEmptyAttribute(html_names::kAriaLabelledbyAttr) ||
      HasNonEmptyAttribute(html_names::kAriaDescribedbyAttr) ||
      HasNonEmptyAttribute(html_names::kAriaDetailsAttr) ||
      HasNonEmptyAttribute(html_names::kAriaRoledescriptionAttr) ||
      HasNonEmptyAttribute(html_names::kTitleAttr)) {
    return HeuristicResult::kHasAriaAttributes;
  }

  // Reverse ARIA relations are evaluated when the canvas or its ignored state
  // updates, not on every external element attribute mutation.
  AXObjectCache* cache = canvas_element.GetDocument().ExistingAXObjectCache();
  if (!cache) {
    return HeuristicResult::kNeedsA11ySupport;
  }
  if (cache->HasReverseAriaRelation(canvas_element)) {
    return HeuristicResult::kHasAriaAttributes;
  }

  // Suppress automatic canvas accessibility when the canvas is inside an
  // application-managed surface (role="application" ancestor, or non-focusable
  // with pointer-events: none) and the document provides a custom accessibility
  // mechanism (offscreen or visually hidden active live region plus an
  // offscreen, visually hidden, or focused text-input proxy).
  if (cache->HasCustomAppA11yMechanism()) {
    if (HasApplicationAncestor(canvas_element)) {
      return HeuristicResult::kManagedByApplication;
    }
    const ComputedStyle* style = canvas_element.GetComputedStyle();
    // Guard IsFocusable(kNoneForAccessibility) against dirty style/layout,
    // because ComputeHeuristicResult() can run synchronously during DOM
    // mutations (e.g., AttributeChanged() after SetNeedsStyleRecalc()).
    bool has_clean_style =
        !canvas_element.NeedsStyleRecalc() &&
        !canvas_element.GetDocument()
             .NeedsLayoutTreeUpdateForNodeIncludingDisplayLocked(
                 canvas_element);
    if (has_clean_style &&
        !canvas_element.IsFocusable(
            Element::UpdateBehavior::kNoneForAccessibility) &&
        style && style->UsedPointerEvents() == EPointerEvents::kNone) {
      return HeuristicResult::kManagedByApplication;
    }
  }

  return HeuristicResult::kNeedsA11ySupport;
}

bool HTMLCanvasAccessibilityManager::IsTooSmall(
    const HTMLCanvasElement& canvas_element) {
  gfx::SizeF layout_size;
  if (auto* layout_box =
          DynamicTo<LayoutBox>(canvas_element.GetLayoutObject())) {
    if (layout_box->GetLayoutResults().empty()) {
      layout_size = gfx::SizeF(canvas_element.Size());
    } else {
      layout_size.set_width(layout_box->LogicalWidth().ToFloat());
      layout_size.set_height(layout_box->LogicalHeight().ToFloat());
    }
  } else {
    layout_size = gfx::SizeF(canvas_element.Size());
  }
  return layout_size.width() < kMinPixelSizeForTextVisibility ||
         layout_size.height() < kMinPixelSizeForTextVisibility;
}

void HTMLCanvasAccessibilityManager::OnResize() {
  ClearRenderedText();
  OnUpdate();
}

void HTMLCanvasAccessibilityManager::OnUpdate() {
  if (!is_ignored_.has_value()) {
    return;
  }
  SetHeuristicResult(ComputeHeuristicResult(*canvas_element_, *is_ignored_));
}

void HTMLCanvasAccessibilityManager::OnOriginTainted() {
  annotation_timer_.Stop();
  ClearAnnotationDeadline();
  has_requested_annotation_ = false;
  // In advanced mode, mark the canvas element dirty so AXCanvasAnnotator drops
  // cached or in-flight annotation state even if ARIA attributes or fallback
  // content caused the canvas to exit kNeedsA11ySupport after an earlier
  // annotation, or if a posted NotifyCanvasIgnoredStateChanged(false) task has
  // not yet updated `is_ignored_`.
  if (features::GetCanvasAccessibilityMode() ==
      features::CanvasAccessibilityMode::kAdvanced) {
    if (AXObjectCache* cache =
            canvas_element_->GetDocument().ExistingAXObjectCache()) {
      cache->MarkElementDirty(canvas_element_);
    }
  }
}

bool HTMLCanvasAccessibilityManager::ShouldCaptureRenderedText() const {
  // Do not capture text runs or update annotations when the canvas
  // accessibility feature is disabled.
  if (!base::FeatureList::IsEnabled(::features::kAccessibilityCanvas)) {
    return false;
  }
  // Capture speculatively before AXObject provides ignored state, or when
  // accessibility support is determined to be needed.
  return !is_ignored_.has_value() || NeedsA11ySupport();
}

void HTMLCanvasAccessibilityManager::SetHeuristicResult(
    HeuristicResult result) {
  if (heuristic_result_ == result) {
    return;
  }
  heuristic_result_ = result;

  DCHECK(is_ignored_.has_value());

  if (!is_uma_recorded_) {
    uma_timer_.StartOneShot(HTMLCanvasAccessibilityManager::kUMATimerDelay,
                            FROM_HERE);
  }

  if (heuristic_result_ != HeuristicResult::kNeedsA11ySupport) {
    // Accessibility support is not needed; cancel pending annotation request
    // and clear captured text runs.
    annotation_timer_.Stop();
    ClearAnnotationDeadline();
    has_requested_annotation_ = false;
    ClearRenderedText();
    canvas_annotation_ = String();
    return;
  }

  if (base::FeatureList::IsEnabled(::features::kAccessibilityCanvas)) {
    ScheduleAnnotationIfNeeded();
  }
}

void HTMLCanvasAccessibilityManager::RecordUma(TimerBase*) {
  if (is_uma_recorded_) {
    return;
  }
  is_uma_recorded_ = true;
  base::UmaHistogramEnumeration("Accessibility.Canvas.HeuristicResult",
                                heuristic_result_);
  // Only record the number of 2D text runs when `kAccessibilityCanvas` is
  // enabled; otherwise `text_runs_` is never populated.
  if (NeedsA11ySupport() &&
      base::FeatureList::IsEnabled(::features::kAccessibilityCanvas)) {
    base::UmaHistogramCounts100("Accessibility.Canvas.2DTextRunsCount",
                                base::saturated_cast<int>(text_runs_.size()));
  }
}

void HTMLCanvasAccessibilityManager::FlushUmaIfNeeded() {
  if (uma_timer_.IsActive()) {
    uma_timer_.Stop();
    RecordUma(nullptr);
  }
}

void HTMLCanvasAccessibilityManager::RecordRenderedText(
    const String& text,
    const gfx::RectF& bounds,
    float font_height) {
  if (!ShouldCaptureRenderedText()) {
    return;
  }

  // No need to capture empty text or bounds, or zero font height.
  if (font_height == 0 || text.empty() || bounds.IsEmpty()) {
    return;
  }

  // Check for overwrite.
  for (auto& run : text_runs_) {
    if (SufficientlyOverlapping(run.bounds, bounds)) {
      run.text = text;
      run.font_height = font_height;
      return;
    }
  }
  text_runs_.push_back(RenderedTextRun{text, bounds, font_height});
}

void HTMLCanvasAccessibilityManager::ClearRenderedText(const gfx::RectF& rect) {
  if (!ShouldCaptureRenderedText()) {
    return;
  }

  // Remove runs that are mostly inside `rect`
  EraseIf(text_runs_, [&rect](const RenderedTextRun& run) {
    gfx::RectF intersection = gfx::IntersectRects(run.bounds, rect);
    if (intersection.IsEmpty()) {
      return false;
    }
    float run_area = run.bounds.size().GetArea();
    if (run_area == 0) {
      return true;
    }
    return (intersection.size().GetArea() / run_area) >
           HTMLCanvasAccessibilityManager::kSufficientlyOverlappingThreshold;
  });
}

void HTMLCanvasAccessibilityManager::ClearRenderedText() {
  text_runs_.clear();
}

void HTMLCanvasAccessibilityManager::UpdateAnnotation() {
  String new_annotation;
  if (!text_runs_.empty()) {
    // Sort runs: Y (top to bottom), then X (left to right)
    // TODO(crbug.com/498093320): Add language direction (LTR/RTL) to TextRuns
    // tests.
    Vector<RenderedTextRun> sorted_runs = text_runs_;
    std::sort(sorted_runs.begin(), sorted_runs.end(),
              [](const RenderedTextRun& a, const RenderedTextRun& b) {
                float y_diff = a.bounds.y() - b.bounds.y();
                float same_line_threshold =
                    std::min(a.font_height, b.font_height) *
                    HTMLCanvasAccessibilityManager::kSameLineFontRatioThreshold;
                if (std::abs(y_diff) < same_line_threshold) {
                  return a.bounds.x() < b.bounds.x();
                }
                return a.bounds.y() < b.bounds.y();
              });

    StringBuilder builder;
    for (const auto& run : sorted_runs) {
      if (!builder.empty()) {
        // TODO(crbug.com/498093320): This may add space in the middle of words
        // as there can be cases where a word is split into multiple runs.
        // Consider using font height to determine if the gap is large enough to
        // require a space.
        builder.Append(' ');
      }
      builder.Append(run.text);
    }
    new_annotation = builder.ReleaseString();
  }

  // Only mark the canvas element dirty when the synthesized annotation changes
  // to avoid triggering redundant accessibility tree serialization on every
  // frame.
  if (canvas_annotation_ != new_annotation) {
    canvas_annotation_ = std::move(new_annotation);
    if (AXObjectCache* cache =
            canvas_element_->GetDocument().ExistingAXObjectCache()) {
      cache->MarkElementDirty(canvas_element_);
    }
  }

  ScheduleAnnotationIfNeeded();
}

void HTMLCanvasAccessibilityManager::ClearAnnotationDeadline() {
  // Reset the deadline to null.
  annotation_deadline_ = base::TimeTicks();
}

void HTMLCanvasAccessibilityManager::SetAnnotationDeadline() {
  // Set the deadline to `kMaxAnnotationDelay` after now to ensure that
  // annotation is not rescheduled beyond the deadline.
  annotation_deadline_ = base::TimeTicks::Now() +
                         HTMLCanvasAccessibilityManager::kMaxAnnotationDelay;
}

bool HTMLCanvasAccessibilityManager::ShouldRequestAnnotation() const {
  if (features::GetCanvasAccessibilityMode() !=
      features::CanvasAccessibilityMode::kAdvanced) {
    return false;
  }
  // Never request annotation on canvases that are tainted by cross-origin data
  // or blocked from readback by document settings (crbug.com/581379623).
  if (!NeedsA11ySupport() || !canvas_element_->OriginClean()) {
    return false;
  }
  // Visual annotation is needed if no text is extracted, or too much text is
  // extracted.
  // TODO(crbug.com/498093320): Add histogram metrics on annotation results to
  // help planning for threshold updates, including:
  //  - How much text gets extracted from canvases with zero text runs?
  //  - For various ranges of text run size, how different is the visual
  //    annotation from the canvas annotation?
  //  - What percentage of canvases that need visual annotation never get
  //    annotated? (e.g. due to the timer getting reset constantly.)
  return text_runs_.empty() ||
         text_runs_.size() > HTMLCanvasAccessibilityManager::kMaxTextRuns;
}

void HTMLCanvasAccessibilityManager::TriggerAnnotation(TimerBase*) {
  ClearAnnotationDeadline();
  has_requested_annotation_ = true;
  if (AXObjectCache* cache =
          canvas_element_->GetDocument().ExistingAXObjectCache()) {
    // Marking the element dirty forces an accessibility tree serialization
    // update, during which AXCanvasAnnotator will see the dirty state and
    // invoke the annotation service.
    cache->MarkElementDirty(canvas_element_);
  }
}

void HTMLCanvasAccessibilityManager::ScheduleAnnotationIfNeeded() {
  if (ShouldRequestAnnotation()) {
    if (!annotation_timer_.IsActive()) {
      SetAnnotationDeadline();
      annotation_timer_.StartOneShot(
          HTMLCanvasAccessibilityManager::kAnnotationDelay, FROM_HERE);
    } else {
      if (base::TimeTicks::Now() < annotation_deadline_) {
        annotation_timer_.StartOneShot(
            HTMLCanvasAccessibilityManager::kAnnotationDelay, FROM_HERE);
      }
    }
  } else {
    annotation_timer_.Stop();
    ClearAnnotationDeadline();
    has_requested_annotation_ = false;
  }
}

void HTMLCanvasAccessibilityManager::Trace(Visitor* visitor) const {
  visitor->Trace(uma_timer_);
  visitor->Trace(annotation_timer_);
  visitor->Trace(canvas_element_);
}

}  // namespace blink
