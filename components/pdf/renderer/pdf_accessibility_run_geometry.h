// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_RUN_GEOMETRY_H_
#define COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_RUN_GEOMETRY_H_

#include <stddef.h>

#include "base/containers/span.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"

namespace chrome_pdf {
struct AccessibilityTextRunInfo;
}  // namespace chrome_pdf

namespace pdf {

// Tolerance used for comparisons, so that values that differ only by floating
// point imprecision compare as equal.
inline constexpr float kComparisonEpsilon = 0.01f;

// Maximum number of characters in a text run for it to be considered a
// superscript or subscript. Superscripts and subscripts are short markers or
// expressions (e.g., footnote numbers, citations, or chemical indices), not
// full phrases or sentences.
inline constexpr size_t kMaxSuperOrSubScriptCharCount = 8;

// Returns whether two vertical spans overlap enough to be on the same line.
bool DoBoundsOverlapOnLine(float top1,
                           float height1,
                           float top2,
                           float height2);

// Checks whether `candidate` is positioned and sized like a superscript or
// subscript relative to `host` on the same visual line.
ax::mojom::TextPosition ClassifySuperOrSubScriptRelativeToHost(
    const chrome_pdf::AccessibilityTextRunInfo& candidate,
    const chrome_pdf::AccessibilityTextRunInfo& host);

// Returns whether `candidate` is raised like a superscript on `host`'s line,
// e.g. a footnote marker or an accent emitted as its own run.
bool IsSmallRaisedRun(const chrome_pdf::AccessibilityTextRunInfo& candidate,
                      const chrome_pdf::AccessibilityTextRunInfo& host);

// Returns whether `run1` and `run2` are on the same visual line.
bool AreRunsOnSameLine(const chrome_pdf::AccessibilityTextRunInfo& run1,
                       const chrome_pdf::AccessibilityTextRunInfo& run2);

// Returns the right edge of the visual line that starts with the text run at
// `run_index`.
float GetLineRightEdge(
    base::span<const chrome_pdf::AccessibilityTextRunInfo> text_runs,
    size_t run_index);

}  // namespace pdf

#endif  // COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_RUN_GEOMETRY_H_
