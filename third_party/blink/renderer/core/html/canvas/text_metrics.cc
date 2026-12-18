// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/canvas/text_metrics.h"

#include "third_party/blink/renderer/bindings/core/v8/v8_canvas_text_baseline.h"
#include "third_party/blink/renderer/core/html/canvas/shaped_text.h"
#include "third_party/blink/renderer/platform/fonts/font.h"
#include "third_party/blink/renderer/platform/fonts/font_metrics.h"
#include "third_party/blink/renderer/platform/fonts/simple_font_data.h"
#include "ui/gfx/geometry/rect_f.h"

namespace blink {

constexpr int kHangingAsPercentOfAscent = 80;

float TextMetrics::GetFontBaseline(
    const V8CanvasTextBaseline::Enum text_baseline,
    const SimpleFontData& font_data) {
  FontMetrics font_metrics = font_data.GetFontMetrics();
  switch (text_baseline) {
    case V8CanvasTextBaseline::Enum::kTop:
      return font_data.NormalizedTypoAscent().ToFloat();
    case V8CanvasTextBaseline::Enum::kHanging:
      if (font_metrics.HangingBaseline().has_value()) {
        return font_metrics.HangingBaseline().value();
      }
      // According to
      // http://wiki.apache.org/xmlgraphics-fop/LineLayout/AlignmentHandling
      // "FOP (Formatting Objects Processor) puts the hanging baseline at 80% of
      // the ascender height"
      return font_metrics.FloatAscent(FontBaseline::kAlphabetic,
                                      FontMetrics::ApplyBaselineTable(true)) *
             kHangingAsPercentOfAscent / 100.0;
    case V8CanvasTextBaseline::Enum::kIdeographic:
      if (font_metrics.IdeographicBaseline().has_value()) {
        return font_metrics.IdeographicBaseline().value();
      }
      return -font_metrics.FloatDescent(FontBaseline::kAlphabetic,
                                        FontMetrics::ApplyBaselineTable(true));
    case V8CanvasTextBaseline::Enum::kBottom:
      return -font_data.NormalizedTypoDescent().ToFloat();
    case V8CanvasTextBaseline::Enum::kMiddle: {
      const FontHeight metrics = font_data.NormalizedTypoAscentAndDescent();
      return (metrics.ascent.ToFloat() - metrics.descent.ToFloat()) / 2.0f;
    }
    case V8CanvasTextBaseline::Enum::kAlphabetic:
      if (font_metrics.AlphabeticBaseline().has_value()) {
        return font_metrics.AlphabeticBaseline().value();
      }
      return 0;
    default:
      // Do nothing.
      return 0;
  }
}

void TextMetrics::Trace(Visitor* visitor) const {
  visitor->Trace(baselines_);
  ScriptWrappable::Trace(visitor);
}

TextMetrics::TextMetrics(const ShapedText& shaped_text)
    : baselines_(Baselines::Create()) {
  const Font* font = shaped_text.GetFont();
  const SimpleFontData* font_data = font ? font->PrimaryFont() : nullptr;
  if (!font_data) {
    return;
  }

  width_ = shaped_text.width();
  const gfx::RectF& glyph_bounds = shaped_text.GlyphBounds();
  const float text_align_dx = shaped_text.TextAlignDx();

  actual_bounding_box_left_ = -glyph_bounds.x() + text_align_dx;
  actual_bounding_box_right_ = glyph_bounds.right() - text_align_dx;

  PopulateVerticalMetrics(*font_data, glyph_bounds, shaped_text.BaselineY());
}

TextMetrics::TextMetrics(const ShapedText& shaped_text,
                         uint32_t start,
                         uint32_t end,
                         double run_x,
                         double run_width,
                         const SimpleFontData* font_data)
    : baselines_(Baselines::Create()) {
  const Font* font = shaped_text.GetFont();
  const SimpleFontData* effective_font_data =
      font_data ? font_data : (font ? font->PrimaryFont() : nullptr);
  if (!effective_font_data) {
    return;
  }

  width_ = run_width;
  gfx::RectF glyph_bounds = shaped_text.ComputeGlyphBoundsForRange(start, end);
  float run_visual_left = static_cast<float>(run_x) + shaped_text.TextAlignDx();
  glyph_bounds.Offset(-run_visual_left, 0.0f);

  actual_bounding_box_left_ = -glyph_bounds.x();
  actual_bounding_box_right_ = glyph_bounds.right();

  // Text is drawn at the primary font's baseline, even for the runs that use
  // fallback fonts, so the metrics of all the fonts are relative to it.
  PopulateVerticalMetrics(*effective_font_data, glyph_bounds,
                          shaped_text.BaselineY());
}

void TextMetrics::PopulateVerticalMetrics(const SimpleFontData& font_data,
                                          const gfx::RectF& glyph_bounds,
                                          float baseline_y) {
  const FontMetrics& font_metrics = font_data.GetFontMetrics();
  const float ascent = font_metrics.FloatAscent(
      FontBaseline::kAlphabetic, FontMetrics::ApplyBaselineTable(true));
  const float descent = font_metrics.FloatDescent(
      FontBaseline::kAlphabetic, FontMetrics::ApplyBaselineTable(true));
  font_bounding_box_ascent_ = ascent - baseline_y;
  font_bounding_box_descent_ = descent + baseline_y;
  actual_bounding_box_ascent_ = -glyph_bounds.y() - baseline_y;
  actual_bounding_box_descent_ = glyph_bounds.bottom() + baseline_y;
  // TODO(kojii): We use normalized sTypoAscent/Descent here, but this should be
  // revisited when the spec evolves.
  const FontHeight normalized_typo_metrics =
      font_data.NormalizedTypoAscentAndDescent();
  em_height_ascent_ = normalized_typo_metrics.ascent - baseline_y;
  em_height_descent_ = normalized_typo_metrics.descent + baseline_y;

  // Setting baselines:
  if (font_metrics.AlphabeticBaseline().has_value()) {
    baselines_->setAlphabetic(font_metrics.AlphabeticBaseline().value() -
                              baseline_y);
  } else {
    baselines_->setAlphabetic(-baseline_y);
  }

  if (font_metrics.HangingBaseline().has_value()) {
    baselines_->setHanging(font_metrics.HangingBaseline().value() - baseline_y);
  } else {
    baselines_->setHanging(ascent * kHangingAsPercentOfAscent / 100.0f -
                           baseline_y);
  }

  if (font_metrics.IdeographicBaseline().has_value()) {
    baselines_->setIdeographic(font_metrics.IdeographicBaseline().value() -
                               baseline_y);
  } else {
    baselines_->setIdeographic(-descent - baseline_y);
  }
}

}  // namespace blink
