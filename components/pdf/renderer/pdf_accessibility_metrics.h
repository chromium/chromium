// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_METRICS_H_
#define COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_METRICS_H_

namespace pdf {

// LINT.IfChange(HeadingClassifier)
// Heuristic rules used to classify a text block as a heading.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class HeadingClassifier {
  // Not classified as a heading. This value is not logged.
  kNone = 0,
  // Classified based on font size.
  kFontSize = 1,
  // Classified based on bold styling.
  kBoldStyle = 2,
  // Classified because all characters are uppercase.
  kAllUppercase = 3,
  // Classified due to semi-bold font weight (600).
  kSemiBoldWeight = 4,
  // Classified by looking at the font name to determine styling.
  kFontName = 5,
  // Classified by looking at text color when it differs from body text color.
  kTextColor = 6,

  kMaxValue = kTextColor,
};
// LINT.ThenChange(//tools/metrics/histograms/enums.xml:PdfAccessibilityHeadingClassifier)

// LINT.IfChange(PdfAccessibilityListStartReason)
// Heuristic rules that started a list.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class ListStartReason {
  kUnorderedMarker = 0,
  kNestedOnlyMarker = 1,
  kDecimalStartsAtOne = 2,
  kDecimalStartsAboveOne = 3,
  kLowerAlphaStartsAtA = 4,
  kLowerAlphaStartsAboveA = 5,
  kLowerRomanStartsAtI = 6,
  kLowerRomanStartsAboveI = 7,

  kMaxValue = kLowerRomanStartsAboveI,
};
// LINT.ThenChange(//tools/metrics/histograms/enums.xml:PdfAccessibilityListStartReason)

// LINT.IfChange(PdfAccessibilityListEndReason)
// Heuristic conditions that ended a list.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class ListEndReason {
  kPageEnd = 0,
  kNewListMarker = 1,
  kShallowerMarker = 2,
  kOutdent = 3,
  kOutOfSequenceMarker = 4,
  kGraphic = 5,
  kHeaderFooter = 6,
  kParagraph = 7,
  kHeading = 8,
  kTable = 9,
  kCellEnd = 10,

  kMaxValue = kCellEnd,
};
// LINT.ThenChange(//tools/metrics/histograms/enums.xml:PdfAccessibilityListEndReason)

// LINT.IfChange(HeaderFooterRepetition)
// How a heuristically detected header or footer's text repeats across pages in
// an untagged PDF. Headers are compared only with headers, and footers only
// with footers.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class HeaderFooterRepetition {
  // Text matches no other header or footer in the document.
  kUnique = 0,
  // Text exactly matches another header or footer in the document.
  kRepeating = 1,
  // Text matches another header or footer only after digits are normalized,
  // e.g. "Page 3" and "Page 4".
  kIncremental = 2,

  kMaxValue = kIncremental,
};
// LINT.ThenChange(//tools/metrics/histograms/enums.xml:PdfAccessibilityHeaderFooterRepetition)

// LINT.IfChange(PdfAccessibilityTableCandidateOutcome)
// Whether a candidate table in an untagged PDF was kept, or the first check
// that rejected it. Each table type is recorded in its own histogram, and some
// values apply only to some table types.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class TableCandidateOutcome {
  kAccepted = 0,

  // Rejection reasons.

  // Grid only: a ruling line extends well past the grid, e.g. a chart axis.
  kOvershootingLines = 1,
  // No text in the candidate, e.g. a drawing.
  kEmpty = 2,
  // Text in the candidate is covered by a link, highlight, or form graphic.
  kHasAnnotation = 3,
  // Text in the candidate is right-to-left, e.g. Arabic or Hebrew. Cells are
  // ordered left to right, so they'd be read in the wrong order.
  // TODO(crbug.com/574033561): Accept these once right-to-left tables are
  // supported.
  kRightToLeftText = 4,
  // Grid only: too many text runs cross a column line, e.g. chart gridlines.
  kRunsCrossingColumns = 5,
  // Mostly vertical text, e.g. a sideways table.
  kVerticalText = 6,
  // Grid only: smaller than 2x2 after trimming empty outer rows and columns.
  kTooSmallAfterTrimming = 7,
  // Too few cells with text.
  kTooSparse = 8,
  // Shares text with another table that was kept, e.g. a nested grid.
  kOverlappingTable = 9,

  kMaxValue = kOverlappingTable,
};
// LINT.ThenChange(//tools/metrics/histograms/enums.xml:PdfAccessibilityTableCandidateOutcome)

// LINT.IfChange(PdfAccessibilityTableCaptionOutcome)
// Whether a heuristically detected table in an untagged PDF got a caption from
// the block above it, or the first check that rejected it.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class TableCaptionOutcome {
  // Block above the table was a paragraph and became its caption.
  kFromParagraph = 0,
  // Block above the table was a heading and became its caption.
  kFromHeading = 1,

  // Rejection reasons.

  // No open block directly preceded the table's first text run, or the run
  // before the table wasn't above it (e.g. first run on the page, preceded by
  // another table or a figure, or preceded by text beside the table).
  kNoBlockAbove = 2,
  // Preceding block wasn't a paragraph or heading (e.g. a list item, header,
  // or footer).
  kNotCandidateRole = 3,
  // Preceding block didn't start with a label and number (e.g. "Table 1:").
  kNoLabelAndNumber = 4,
  // Preceding block didn't overlap the table horizontally.
  kNoHorizontalOverlap = 5,
  // Text lay in the vertical gap between the preceding block and the table.
  kHasTextInGap = 6,
  // Preceding block sat directly below an uncaptioned table, so it may belong
  // to that table instead.
  kBelowUncaptionedTable = 7,
  // Preceding block also sat directly above another table, e.g. side-by-side
  // captions merged into one block.
  kAboveOtherTable = 8,

  kMaxValue = kAboveOtherTable,
};
// LINT.ThenChange(//tools/metrics/histograms/enums.xml:PdfAccessibilityTableCaptionOutcome)

// LINT.IfChange(PdfAccessibilityTableCellTextContent)
// Text block structure built inside a non-empty cell of a heuristically
// detected table in an untagged PDF. Cells only hold text for now.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class TableCellTextContent {
  // Single unwrapped paragraph (`kCell -> kStaticText`).
  kPlainText = 0,
  // Two or more `kParagraph` blocks and no lists.
  kMultipleParagraphs = 1,
  // One or more `kList` blocks and no `kParagraph` blocks.
  kListOnly = 2,
  // At least one `kParagraph` block and at least one `kList` block.
  kParagraphAndList = 3,

  kMaxValue = kParagraphAndList,
};
// LINT.ThenChange(//tools/metrics/histograms/enums.xml:PdfAccessibilityTableCellTextContent)

// LINT.IfChange(PdfAccessibilityTableDetectionLimitExceeded)
// A size limit exceeded on a page of an untagged PDF, which drops possible
// table borders or grids.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class TableDetectionLimitExceeded {
  // A path had more than `kMaxSegmentsPerPath` segments (in
  // pdf/pdfium/pdfium_page.cc), so it was skipped.
  kMaxSegmentsPerPath = 0,
  // The page's stroked or filled paths had more than `kMaxSegmentsPerPage`
  // segments in total, so the rest were skipped.
  kMaxSegmentsPerPage = 1,
  // The page had more than `kMaxRulingLinesPerDirection` horizontal or vertical
  // ruling lines (in pdf_accessibility_table_detector.cc), so no grids were
  // detected.
  kMaxRulingLinesPerDirection = 2,

  kMaxValue = kMaxRulingLinesPerDirection,
};
// LINT.ThenChange(//tools/metrics/histograms/enums.xml:PdfAccessibilityTableDetectionLimitExceeded)

// LINT.IfChange(PdfAccessibilityImageClassification)
// The first matching trait, in the order below, of an image added to the
// accessibility tree of a PDF page that Chrome didn't OCR.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class ImageClassification {
  // None of the traits below.
  kNormalImage = 0,
  // Below 5px in width or height, but kept because it has alt text.
  kSmallWithAltText = 1,
  // Covers >= 80% of the page area or >= 85% of the page height, the same as
  // full-page form graphics (e.g. slide background, full-page scan, or
  // sidebar).
  kFullPageBackground = 2,
  // Contains the center of a text run, e.g. a scan under an OCR text layer, or
  // a banner or watermark behind text.
  kOverlapsText = 3,
  // Aspect ratio >= 10:1 at any size (e.g. rule, divider, or scan slice).
  kThinStrip = 4,
  // Not a thin strip, and max side < 32px (e.g. bullet, checkbox, or small
  // logo).
  kTinyIcon = 5,
  // Fully inside the top 10% or bottom 10% of the page (e.g. logo).
  kInHeaderOrFooterMargin = 6,

  kMaxValue = kInHeaderOrFooterMargin,
};
// LINT.ThenChange(//tools/metrics/histograms/enums.xml:PdfAccessibilityImageClassification)

// LINT.IfChange(PdfAccessibilityImageBoundsRepetition)
// Whether an image's page-relative bounds match an image on another page of a
// multi-page untagged PDF.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class ImageBoundsRepetition {
  kUnique = 0,
  kRepeating = 1,

  kMaxValue = kRepeating,
};
// LINT.ThenChange(//tools/metrics/histograms/enums.xml:PdfAccessibilityImageBoundsRepetition)

}  // namespace pdf

#endif  // COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_METRICS_H_
