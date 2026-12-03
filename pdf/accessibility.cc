// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "pdf/accessibility.h"

#include <vector>

#include "base/check.h"
#include "pdf/accessibility_structs.h"
#include "pdf/pdfium/pdfium_engine.h"
#include "services/screen_ai/buildflags/buildflags.h"

namespace chrome_pdf {

void GetAccessibilityInfo(PDFiumEngine* engine,
                          int32_t page_index,
                          AccessibilityPageInfo& page_info,
                          std::vector<AccessibilityTextRunInfo>& text_runs,
                          std::vector<AccessibilityCharInfo>& chars,
                          AccessibilityPageObjects& page_objects) {
  PDFiumPage* page = engine->GetPage(page_index);
  CHECK(page);

  text_runs = page->GetTextRunInfo();
  chars = page->GetCharInfo();

  page_info.page_index = page_index;
  page_info.bounds = page->rect();
  page_info.char_count = chars.size();
#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  page_info.is_searchified = page->IsPageSearchified();
#else
  page_info.is_searchified = false;
#endif
  page_objects.images = page->GetImageInfo();
  page_info.text_run_count = text_runs.size();
  page_objects.links = page->GetLinkInfo();
  page_objects.highlights = page->GetHighlightInfo();
  page_objects.graphics = page->GetFormGraphicInfo();
  page_objects.line_segments = page->GetLineSegmentInfo();
  page_objects.filled_rects = page->GetFilledRectInfo();
  page_objects.segment_limits_exceeded = page->GetSegmentLimitsExceeded();
}

}  // namespace chrome_pdf
