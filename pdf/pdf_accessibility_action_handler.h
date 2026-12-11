// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef PDF_PDF_ACCESSIBILITY_ACTION_HANDLER_H_
#define PDF_PDF_ACCESSIBILITY_ACTION_HANDLER_H_

namespace chrome_pdf {

struct AccessibilityActionData;
struct PageCharacterIndex;

class PdfAccessibilityActionHandler {
 public:
  virtual ~PdfAccessibilityActionHandler() = default;

  virtual void EnableAccessibility() = 0;
  virtual void HandleAccessibilityAction(
      const AccessibilityActionData& action_data) = 0;
  virtual void LoadOrReloadAccessibility() = 0;

  // Highlights the text between `start` and `end` in the selection color
  // without changing the selection. See `PDFiumEngine::SetBlockHighlight()` in
  // `pdf/pdfium/pdfium_engine.h`.
  virtual void SetBlockHighlight(const PageCharacterIndex& start,
                                 const PageCharacterIndex& end) = 0;

  // Removes the highlight set by `SetBlockHighlight()`, if any. See
  // `PDFiumEngine::ClearBlockHighlight()` in `pdf/pdfium/pdfium_engine.h`.
  virtual void ClearBlockHighlight() = 0;
};

}  // namespace chrome_pdf

#endif  // PDF_PDF_ACCESSIBILITY_ACTION_HANDLER_H_
