// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/pdf/renderer/pdf_accessibility_run_geometry.h"

#include <algorithm>

#include "base/check.h"
#include "pdf/accessibility_structs.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/gfx/geometry/rect_f.h"

namespace pdf {

namespace {

// Font size ratio below which a run counts as substantially smaller than the
// text beside it on the same line, such as a superscript.
constexpr float kSmallTextFontSizeRatio = 0.85f;

// Vertical tolerance (as a fraction of the host run's height) allowed when
// checking whether a superscript or subscript run stays near the host run's
// vertical span.
constexpr float kSuperOrSubScriptVerticalToleranceRatio = 0.10f;

// Maximum horizontal gap (as a fraction of the host run's height) between a
// superscript or subscript run and its host run.
//
// Leaves room for a word space between them. A host with no capitals or
// descenders, such as "with", has a glyph box well under its font size, while a
// space in a monospace font such as Courier is 0.6 em wide.
constexpr float kMaxSuperOrSubScriptHorizontalGapRatio = 1.5f;

}  // namespace

bool DoBoundsOverlapOnLine(float top1,
                           float height1,
                           float top2,
                           float height2) {
  if (height1 == 0.0f || height2 == 0.0f) {
    return false;
  }

  float clamped_top = std::max(top1, top2);
  float clamped_bottom = std::min(top1 + height1, top2 + height2);
  if (clamped_bottom < clamped_top) {
    return false;
  }

  // See if it falls within the line (within the threshold). Measure against
  // the shorter box when the enhancements flag is enabled so a smaller raised
  // or lowered run still counts as sharing the line with its taller neighbor.
  float reference_height =
      features::IsPdfAccessibilityHeuristicEnhancementsEnabled()
          ? std::min(height1, height2)
          : height2;
  float coverage = (clamped_bottom - clamped_top) / reference_height;
  constexpr float kLineCoverageThreshold = 0.25f;
  if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
    // Include an exact 25% overlap, with epsilon tolerance for floating-point
    // rounding from PDF point-to-pixel scaling.
    return (coverage + kComparisonEpsilon) >= kLineCoverageThreshold;
  }
  return coverage > kLineCoverageThreshold;
}

ax::mojom::TextPosition ClassifySuperOrSubScriptRelativeToHost(
    const chrome_pdf::AccessibilityTextRunInfo& candidate,
    const chrome_pdf::AccessibilityTextRunInfo& host) {
  if (candidate.style.font_size <= 0.0f || host.style.font_size <= 0.0f ||
      candidate.bounds.height() <= 0.0f || host.bounds.height() <= 0.0f) {
    return ax::mojom::TextPosition::kNone;
  }

  // Must be short and substantially smaller in font size than the host run.
  if (candidate.len > kMaxSuperOrSubScriptCharCount ||
      candidate.style.font_size >=
          host.style.font_size * kSmallTextFontSizeRatio) {
    return ax::mojom::TextPosition::kNone;
  }

  // Must be horizontally adjacent to the host run, so that smaller text in a
  // separate column, sidebar, or table cell on the same visual line is not
  // misclassified.
  const float horizontal_gap =
      std::max(candidate.bounds.x() - host.bounds.right(),
               host.bounds.x() - candidate.bounds.right());
  if (horizontal_gap >
      host.bounds.height() * kMaxSuperOrSubScriptHorizontalGapRatio) {
    return ax::mojom::TextPosition::kNone;
  }

  const float candidate_top = candidate.bounds.y();
  const float candidate_bottom = candidate.bounds.bottom();
  const float candidate_mid = candidate.bounds.CenterPoint().y();

  const float host_top = host.bounds.y();
  const float host_bottom = host.bounds.bottom();
  const float host_mid = host.bounds.CenterPoint().y();
  const float tolerance =
      host.bounds.height() * kSuperOrSubScriptVerticalToleranceRatio;

  // Must be on the same visual line as the host run. A raised run whose glyph
  // box ends at the host's top edge, such as a footnote marker, doesn't
  // overlap the host vertically but is still on its line.
  const bool is_raised_to_host_top =
      candidate_top < host_top && candidate_bottom >= host_top - tolerance;
  if (!is_raised_to_host_top &&
      !DoBoundsOverlapOnLine(candidate_top, candidate.bounds.height(), host_top,
                             host.bounds.height())) {
    return ax::mojom::TextPosition::kNone;
  }

  // Superscript: vertical center sits above the host's vertical center, and
  // bottom does not extend significantly past the host's vertical center.
  // Bounds come from glyph boxes, so a smaller run on the host's baseline that
  // lacks descenders while the host has a descender (e.g. 'p' or 'g') ends at
  // the shared baseline rather than in the upper half of the host's box, and is
  // not a superscript.
  if (candidate_mid < host_mid && candidate_bottom <= host_mid + tolerance) {
    return ax::mojom::TextPosition::kSuperscript;
  }

  // Subscript: vertical center sits below the host's vertical center, the top
  // does not rise significantly above the host's top, and the bottom drops past
  // the host's bottom. Bounds come from glyph boxes, so a run that merely sets
  // smaller type on the host's baseline, such as an acronym in small caps,
  // shares the host's bottom edge and is not a subscript.
  if (candidate_mid > host_mid && candidate_top >= host_top - tolerance &&
      candidate_bottom > host_bottom) {
    return ax::mojom::TextPosition::kSubscript;
  }

  return ax::mojom::TextPosition::kNone;
}

bool IsSmallRaisedRun(const chrome_pdf::AccessibilityTextRunInfo& candidate,
                      const chrome_pdf::AccessibilityTextRunInfo& host) {
  return features::IsPdfAccessibilityHeuristicEnhancementsEnabled() &&
         ClassifySuperOrSubScriptRelativeToHost(candidate, host) ==
             ax::mojom::TextPosition::kSuperscript;
}

bool AreRunsOnSameLine(const chrome_pdf::AccessibilityTextRunInfo& run1,
                       const chrome_pdf::AccessibilityTextRunInfo& run2) {
  return DoBoundsOverlapOnLine(run1.bounds.y(), run1.bounds.height(),
                               run2.bounds.y(), run2.bounds.height()) ||
         IsSmallRaisedRun(run1, run2) || IsSmallRaisedRun(run2, run1);
}

float GetLineRightEdge(
    base::span<const chrome_pdf::AccessibilityTextRunInfo> text_runs,
    size_t run_index) {
  const chrome_pdf::AccessibilityTextRunInfo& first = text_runs[run_index];
  float right = first.bounds.right();
  for (const auto& run : text_runs.subspan(run_index + 1)) {
    if (!AreRunsOnSameLine(first, run)) {
      break;
    }
    right = std::max(right, run.bounds.right());
  }
  return right;
}

float GetLineRightEdgeForSubset(
    base::span<const chrome_pdf::AccessibilityTextRunInfo> text_runs,
    base::span<const size_t> run_indices) {
  CHECK(!run_indices.empty());
  const chrome_pdf::AccessibilityTextRunInfo& first =
      text_runs[run_indices.front()];
  float right = first.bounds.right();
  for (size_t run_index : run_indices.subspan<1u>()) {
    const chrome_pdf::AccessibilityTextRunInfo& run = text_runs[run_index];
    if (!AreRunsOnSameLine(first, run)) {
      break;
    }
    right = std::max(right, run.bounds.right());
  }
  return right;
}

bool OverlapsHorizontally(const gfx::RectF& a, const gfx::RectF& b) {
  return a.x() + kComparisonEpsilon < b.right() &&
         b.x() + kComparisonEpsilon < a.right();
}

bool HasTextInGap(
    base::span<const chrome_pdf::AccessibilityTextRunInfo> text_runs,
    const gfx::RectF& gap) {
  return std::ranges::any_of(
      text_runs, [&gap](const chrome_pdf::AccessibilityTextRunInfo& run) {
        return run.bounds.y() >= gap.y() - kComparisonEpsilon &&
               run.bounds.bottom() <= gap.bottom() + kComparisonEpsilon &&
               OverlapsHorizontally(run.bounds, gap);
      });
}

}  // namespace pdf
