/*
 * Copyright (C) 2012 Google Inc.  All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE COMPUTER, INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE COMPUTER, INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/layout/layout_theme_font_provider.h"

#include "base/no_destructor.h"
#include "build/build_config.h"
#include "third_party/blink/renderer/core/css/font_size_functions.h"
#include "third_party/blink/renderer/core/css_value_keywords.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"

#if BUILDFLAG(IS_WIN)
#include "third_party/blink/renderer/platform/fonts/font_cache.h"
#endif

namespace blink::layout_theme_font_provider {

namespace {

constexpr float kDefaultFontSizeFallback = 16.0;

// Converts |points| to pixels. One point is 1/72 of an inch.
constexpr float PointsToPixels(float points) {
  constexpr float kPixelsPerInch = 96.0f;
  constexpr float kPointsPerInch = 72.0f;
  return points / kPointsPerInch * kPixelsPerInch;
}

// We aim to match IE here.
// -IE uses a font based on the encoding as the default font for form controls.
// -Gecko uses MS Shell Dlg (actually calls GetStockObject(DEFAULT_GUI_FONT),
// which returns MS Shell Dlg)
// -Safari uses Lucida Grande.
//
// FIXME: The only case where we know we don't match IE is for ANSI encodings.
// IE uses MS Shell Dlg there, which we render incorrectly at certain pixel
// sizes (e.g. 15px). So, for now we just use Arial.
const AtomicString& DefaultGuiFont() {
  static const base::NoDestructor<AtomicString> font_face(
      AtomicString::FromLiteral<"Arial">());
  return *font_face;
}

float DefaultFontSize(const Document* document) {
  const Settings* settings = document ? document->GetSettings() : nullptr;

  // The default font size setting may be uninitialized in some cases, like
  // in the calendar picker of an <input type=date> widget.
  if (!settings || !settings->GetDefaultFontSize())
    return kDefaultFontSizeFallback;

  static const unsigned keyword = FontSizeFunctions::InitialKeywordSize();
  static const bool is_monospace = false;
  return FontSizeFunctions::FontSizeForKeyword(document, keyword, is_monospace);
}

}  // namespace

const AtomicString& SystemFontFamily(CSSValueID system_font_id) {
#if BUILDFLAG(IS_WIN)
  switch (system_font_id) {
    case CSSValueID::kSmallCaption:
      return FontCache::SmallCaptionFontFamily();
    case CSSValueID::kMenu:
      return FontCache::MenuFontFamily();
    case CSSValueID::kStatusBar:
      return FontCache::StatusFontFamily();
    default:
      break;
  }
#endif
  return DefaultGuiFont();
}

float SystemFontSize(CSSValueID system_font_id, const Document* document) {
  switch (system_font_id) {
#if BUILDFLAG(IS_WIN)
    case CSSValueID::kSmallCaption:
      return FontCache::SmallCaptionFontHeight();
    case CSSValueID::kMenu:
      return FontCache::MenuFontHeight();
    case CSSValueID::kStatusBar:
      return FontCache::StatusFontHeight();
#endif
    case CSSValueID::kWebkitMiniControl:
    case CSSValueID::kWebkitSmallControl:
    case CSSValueID::kWebkitControl:
      // Why 2 points smaller? Because that's what Gecko does. Note that we
      // are assuming a 96dpi screen, which is the default that we use on
      // Windows.
      return DefaultFontSize(document) - PointsToPixels(2);
    default:
      return DefaultFontSize(document);
  }
}

}  // namespace blink::layout_theme_font_provider
