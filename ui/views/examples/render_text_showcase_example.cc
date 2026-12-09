// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/render_text_showcase_example.h"

#include <stddef.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/function_ref.h"
#include "base/i18n/test/scoped_rtl_for_testing.h"
#include "base/numerics/safe_conversions.h"
#include "build/build_config.h"
#include "cc/paint/paint_flags.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/range/range.h"
#include "ui/gfx/render_text.h"
#include "ui/gfx/shadow_value.h"
#include "ui/gfx/text_constants.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/view.h"

namespace views::examples {

namespace {

const char* PaneTitle(RenderTextShowcaseExample::Pane pane) {
  switch (pane) {
    case RenderTextShowcaseExample::Pane::kFontsAndStyles:
      return "Fonts & Styles";
    case RenderTextShowcaseExample::Pane::kColorsStrokeShadowsFade:
      return "Colors & Effects";
    case RenderTextShowcaseExample::Pane::kBidiAndDirectionality:
      return "BiDi & RTL";
    case RenderTextShowcaseExample::Pane::kSelectionObscuredOffset:
      return "Selection & Offset";
    case RenderTextShowcaseExample::Pane::kElidingAndTruncation:
      return "Eliding";
    case RenderTextShowcaseExample::Pane::kMultilineAndWrapping:
      return "Multiline";
    case RenderTextShowcaseExample::Pane::kComplexScriptsAndEmoji:
      return "Scripts & Emoji";
  }
}

struct CellOptions {
  bool select_all = false;
  int horizontal_inset = 0;
};

// A `View` that renders a fixed grid of `gfx::RenderText` cells onto the Views
// canvas. Each cell paints a white `display_rect` framed by a 1px border
// outside the rect so alignment, clipping, shadow overflow, and fade edges are
// visible.
class RenderTextSheetView : public View {
  METADATA_HEADER(RenderTextSheetView, View)

 public:
  RenderTextSheetView(size_t cols, size_t rows, gfx::Size cell_size)
      : cols_(cols),
        rows_(rows),
        cell_size_(cell_size),
        preferred_size_(kSheetPadding * 2 +
                            base::checked_cast<int>(cols) * cell_size.width() +
                            base::checked_cast<int>(cols - 1) * kCellGap,
                        kSheetPadding * 2 +
                            base::checked_cast<int>(rows) * cell_size.height() +
                            base::checked_cast<int>(rows - 1) * kCellGap) {}

  RenderTextSheetView(const RenderTextSheetView&) = delete;
  RenderTextSheetView& operator=(const RenderTextSheetView&) = delete;
  ~RenderTextSheetView() override = default;

  void AddCell(base::FunctionRef<void(gfx::RenderText*)> configure,
               CellOptions options = {}) {
    const size_t index = cells_.size();
    const size_t col = index % cols_;
    const size_t row = index / cols_;
    CHECK_LT(row, rows_);

    gfx::Rect cell_rect(kSheetPadding + base::checked_cast<int>(col) *
                                            (cell_size_.width() + kCellGap),
                        kSheetPadding + base::checked_cast<int>(row) *
                                            (cell_size_.height() + kCellGap),
                        cell_size_.width(), cell_size_.height());
    if (options.horizontal_inset > 0) {
      cell_rect.Inset(gfx::Insets::VH(0, options.horizontal_inset));
    }

    static constexpr SkColor kSelectionBackgroundColor =
        SkColorSetRGB(0xB3, 0xD7, 0xFF);
    static constexpr SkColor kSelectionTextColor =
        SkColorSetRGB(0x00, 0x20, 0x60);

    auto render_text = gfx::RenderText::CreateRenderText();
    render_text->SetColor(SK_ColorBLACK);
    render_text->set_selection_color(kSelectionTextColor);
    render_text->set_selection_background_focused_color(
        kSelectionBackgroundColor);
    render_text->SetCursorEnabled(false);
    render_text->SetDisplayRect(cell_rect);
    configure(render_text.get());

    cells_.push_back({cell_rect, std::move(render_text), options.select_all});
  }

  // View:
  gfx::Size CalculatePreferredSize(
      const SizeBounds& /*available_size*/) const override {
    return preferred_size_;
  }

  void OnPaint(gfx::Canvas* canvas) override {
    static constexpr SkColor kSheetBackgroundColor =
        SkColorSetRGB(0xEA, 0xEA, 0xEA);
    static constexpr SkColor kCellBorderColor = SkColorSetRGB(0xC0, 0xC0, 0xC0);

    View::OnPaint(canvas);
    canvas->FillRect(GetLocalBounds(), kSheetBackgroundColor);
    for (const Cell& cell : cells_) {
      canvas->FillRect(cell.rect, SK_ColorWHITE);
      gfx::RectF border_rect(cell.rect);
      border_rect.Inset(-0.5f);
      canvas->DrawRect(border_rect, kCellBorderColor);
      cell.render_text->Draw(canvas, cell.select_all);
    }
  }

 private:
  static constexpr int kSheetPadding = 12;
  static constexpr int kCellGap = 10;

  struct Cell {
    gfx::Rect rect;
    std::unique_ptr<gfx::RenderText> render_text;
    bool select_all = false;
  };

  const size_t cols_;
  const size_t rows_;
  const gfx::Size cell_size_;
  const gfx::Size preferred_size_;
  std::vector<Cell> cells_;
};

BEGIN_METADATA(RenderTextSheetView)
END_METADATA

std::unique_ptr<View> BuildFontsAndStylesPane() {
  auto sheet = std::make_unique<RenderTextSheetView>(/*cols=*/2, /*rows=*/7,
                                                     gfx::Size{290, 36});

  // 0: Sans-serif.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetText(u"Sans: The quick brown fox 0123456789");
  });

  // 1: Serif.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Times New Roman, 15px"));
    rt->SetText(u"Serif: The quick brown fox 0123456789");
  });

  // 2: Monospace.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Courier New, 14px"));
    rt->SetText(u"Mono: 0123456789 abcdefghij");
  });

  // 3: Georgia with standard ligatures.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Georgia, 17px"));
    rt->SetText(u"office waffle efficient fi fl");
  });

  // 4: Ranged weights from `THIN` to `BLACK`.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 14px"));
    rt->SetText(u"Thin Light Norm Med Semi Bold Black");
    rt->ApplyWeight(gfx::Font::Weight::THIN, {0, 4});
    rt->ApplyWeight(gfx::Font::Weight::LIGHT, {5, 10});
    rt->ApplyWeight(gfx::Font::Weight::NORMAL, {11, 15});
    rt->ApplyWeight(gfx::Font::Weight::MEDIUM, {16, 19});
    rt->ApplyWeight(gfx::Font::Weight::SEMIBOLD, {20, 24});
    rt->ApplyWeight(gfx::Font::Weight::BOLD, {25, 29});
    rt->ApplyWeight(gfx::Font::Weight::BLACK, {30, 35});
  });

  // 5: Normal, Italic, Bold, Bold+Italic ranges.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetText(u"Normal Italic Bold BoldItalic");
    rt->ApplyStyle(gfx::TEXT_STYLE_ITALIC, true, {7, 13});
    rt->ApplyWeight(gfx::Font::Weight::BOLD, {14, 18});
    rt->ApplyWeight(gfx::Font::Weight::BOLD, {19, 29});
    rt->ApplyStyle(gfx::TEXT_STYLE_ITALIC, true, {19, 29});
  });

  // 6: Underline and heavy underline (composition range).
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetText(u"Normal Underline Composition");
    rt->ApplyStyle(gfx::TEXT_STYLE_UNDERLINE, true, {7, 16});
    rt->SetCompositionRange({17, 28});
  });

  // 7: Default strike-through.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetText(u"Default strike-through text");
    rt->ApplyStyle(gfx::TEXT_STYLE_STRIKE, true, {8, 22});
  });

  // 8: Thick strike-through.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->set_strike_thickness_factor(0.16f);
    rt->SetText(u"Thick strike-through text");
    rt->ApplyStyle(gfx::TEXT_STYLE_STRIKE, true, {6, 20});
  });

  // 9: Combined bold + italic + underline + strike.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetText(u"All styles combined together");
    rt->SetWeight(gfx::Font::Weight::BOLD);
    rt->SetStyle(gfx::TEXT_STYLE_ITALIC, true);
    rt->SetStyle(gfx::TEXT_STYLE_UNDERLINE, true);
    rt->SetStyle(gfx::TEXT_STYLE_STRIKE, true);
  });

  // 10: Ranged font size overrides.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 14px"));
    rt->SetText(u"Tiny Normal Medium Large");
    rt->ApplyFontSizeOverride(10, {0, 4});
    rt->ApplyFontSizeOverride(18, {12, 18});
    rt->ApplyFontSizeOverride(24, {19, 24});
  });

  // 11: Baseline styles (superscript, superior, subscript, inferior).
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 18px"));
    rt->SetText(u"x2 + H2O (a) [b]");
    rt->ApplyBaselineStyle(gfx::BaselineStyle::kSuperscript, {1, 2});
    rt->ApplyBaselineStyle(gfx::BaselineStyle::kSubscript, {6, 7});
    rt->ApplyBaselineStyle(gfx::BaselineStyle::kSuperior, {10, 11});
    rt->ApplyBaselineStyle(gfx::BaselineStyle::kInferior, {14, 15});
  });

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  // `third_party/test_fonts/fontconfig/fonts.conf` leaves `rgba` unset for
  // "Arial"; use its `SubpixelEnabledArial` alias (`Arimo` + `rgba=rgb`) so
  // these cells exercise LCD subpixel rendering vs grayscale suppression.
  static constexpr char kSubpixelFont[] = "SubpixelEnabledArial, 15px";
#else
  static constexpr char kSubpixelFont[] = "Arial, 15px";
#endif

  // 12: Subpixel rendering enabled.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList(kSubpixelFont));
    rt->set_subpixel_rendering_suppressed(false);
    rt->SetText(u"Subpixel rendering allowed");
  });

  // 13: Subpixel rendering suppressed.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList(kSubpixelFont));
    rt->set_subpixel_rendering_suppressed(true);
    rt->SetText(u"Subpixel rendering suppressed");
  });

  return sheet;
}

std::unique_ptr<View> BuildColorsStrokeShadowsFadePane() {
  auto sheet = std::make_unique<RenderTextSheetView>(/*cols=*/2, /*rows=*/6,
                                                     gfx::Size{290, 42});

  // 0: Multi-range colors including translucent alpha.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetText(u"Red Green Blue Orange Alpha");
    rt->ApplyColor(SkColorSetRGB(0xC6, 0x28, 0x28), {0, 3});
    rt->ApplyColor(SkColorSetRGB(0x2E, 0x7D, 0x32), {4, 9});
    rt->ApplyColor(SkColorSetRGB(0x15, 0x65, 0xC0), {10, 14});
    rt->ApplyColor(SkColorSetRGB(0xEF, 0x6C, 0x00), {15, 21});
    rt->ApplyColor(SkColorSetARGB(0x80, 0x6A, 0x1B, 0x9A), {22, 27});
  });

  // 1: Mid-ligature color split on Latin "fi" with underline.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Georgia, 28px"));
    rt->SetText(u"fi office");
    rt->SetStyle(gfx::TEXT_STYLE_UNDERLINE, true);
    rt->ApplyColor(SK_ColorRED, {1, 2});
    rt->ApplyColor(SK_ColorBLUE, {5, 6});
  });

  // 2: Mid-ligature color split on Arabic lam-alef with underline.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 28px"));
    rt->SetText(u"\u0644\u0627 \u0633\u0644\u0627\u0645");
    rt->SetStyle(gfx::TEXT_STYLE_UNDERLINE, true);
    rt->ApplyColor(SK_ColorRED, {0, 1});
    rt->ApplyColor(SK_ColorBLUE, {4, 5});
  });

  // 3: Stroke fill style.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 24px"));
    rt->SetColor(SkColorSetRGB(0x15, 0x65, 0xC0));
    rt->SetFillStyle(cc::PaintFlags::kStroke_Style);
    rt->SetStrokeWidth(1.5f);
    rt->SetText(u"Stroked Text 123");
  });

  // 4: Ranged fill, thin stroke, and thick stroke styles.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 22px"));
    rt->SetText(u"Fill Thin Thick");
    rt->ApplyFillStyle(cc::PaintFlags::kStroke_Style, {5, 9});
    rt->ApplyStrokeWidth(1.0f, {5, 9});
    rt->ApplyFillStyle(cc::PaintFlags::kStroke_Style, {10, 15});
    rt->ApplyStrokeWidth(2.25f, {10, 15});
  });

  // 5: Single drop shadow with `display_rect` clipping.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 18px"));
    rt->SetColor(SkColorSetRGB(0x1A, 0x23, 0x7E));
    rt->set_shadows({gfx::ShadowValue({3, 3}, 4.0,
                                      SkColorSetARGB(0xB0, 0x00, 0x00, 0x00))});
    rt->SetText(u"Drop shadow (clipped)");
  });

  // 6: Multi-shadow with `clip_to_display_rect(false)` overflowing the inset
  // `display_rect` cleanly into its margin.
  sheet->AddCell(
      [](gfx::RenderText* rt) {
        rt->SetFontList(gfx::FontList("Arial, 18px"));
        rt->set_clip_to_display_rect(false);
        rt->set_shadows(
            {gfx::ShadowValue({-4, -3}, 2.0,
                              SkColorSetARGB(0xA0, 0xD3, 0x2F, 0x2F)),
             gfx::ShadowValue({5, 5}, 3.0,
                              SkColorSetARGB(0xA0, 0x19, 0x76, 0xD2))});
        rt->SetText(u"Multi shadow unclipped!");
      },
      {.horizontal_inset = 34});

  // 7: `FADE_TAIL` with `ALIGN_LEFT` on overflowing LTR text.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    rt->SetElideBehavior(gfx::FADE_TAIL);
    rt->SetText(
        u"Left-aligned overflowing text that fades smoothly at the right edge");
  });

  // 8: `FADE_TAIL` with `ALIGN_CENTER` on overflowing LTR text.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    rt->SetElideBehavior(gfx::FADE_TAIL);
    rt->SetText(
        u"Center-aligned overflowing text that fades at both left and right");
  });

  // 9: `FADE_TAIL` with `ALIGN_RIGHT` on overflowing LTR text.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetHorizontalAlignment(gfx::ALIGN_RIGHT);
    rt->SetElideBehavior(gfx::FADE_TAIL);
    rt->SetText(
        u"Right-aligned overflowing text that fades smoothly at the left edge");
  });

  // 10: `FADE_TAIL` with `ALIGN_TO_HEAD` on overflowing RTL Hebrew text.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetHorizontalAlignment(gfx::ALIGN_TO_HEAD);
    rt->SetElideBehavior(gfx::FADE_TAIL);
    rt->SetText(
        u"\u05e9\u05dc\u05d5\u05dd \u05d4\u05e2\u05d5\u05dc\u05dd! "
        u"\u05d8\u05e7\u05e1\u05d8 \u05d0\u05e8\u05d5\u05da "
        u"\u05d1\u05e2\u05d1\u05e8\u05d9\u05ea \u05e9\u05e0\u05e2\u05dc\u05dd "
        u"\u05d1\u05e7\u05e6\u05d4 \u05d4\u05e9\u05de\u05d0\u05dc\u05d9");
  });

  // 11: `FADE_TAIL` with `ALIGN_CENTER` on overflowing RTL Arabic text.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    rt->SetElideBehavior(gfx::FADE_TAIL);
    rt->SetText(
        u"\u0645\u0631\u062d\u0628\u0627 \u0628\u0627\u0644\u0639\u0627\u0644"
        u"\u0645 \u0647\u0630\u0627 \u0646\u0635 \u0639\u0631\u0628\u064a "
        u"\u0637\u0648\u064a\u0644 \u0644\u0627\u062e\u062a\u0628\u0627\u0631 "
        u"\u0627\u0644\u062a\u0644\u0627\u0634\u064a \u0639\u0644\u0649 "
        u"\u0643\u0644\u0627 \u0627\u0644\u062c\u0627\u0646\u0628\u064a\u0646");
  });

  return sheet;
}

std::unique_ptr<View> BuildBidiAndDirectionalityPane() {
  auto sheet = std::make_unique<RenderTextSheetView>(/*cols=*/2, /*rows=*/8,
                                                     gfx::Size{290, 34});

  // 0: Pure LTR.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetHorizontalAlignment(gfx::ALIGN_TO_HEAD);
    rt->SetText(u"Pure LTR text (123)!");
  });

  // 1: Pure RTL Hebrew.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetHorizontalAlignment(gfx::ALIGN_TO_HEAD);
    rt->SetText(u"\u05e9\u05dc\u05d5\u05dd \u05e2\u05d5\u05dc\u05dd (123)!");
  });

  // 2: Pure RTL Arabic (joined shaping).
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetHorizontalAlignment(gfx::ALIGN_TO_HEAD);
    rt->SetText(
        u"\u0645\u0631\u062d\u0628\u0627 \u0628\u0627\u0644\u0639\u0627\u0644"
        u"\u0645!");
  });

  // 3: Mixed LTR-dominant BiDi with Hebrew, Arabic, digits, brackets.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetHorizontalAlignment(gfx::ALIGN_TO_HEAD);
    rt->SetText(
        u"Hello \u05e9\u05dc\u05d5\u05dd 123 \u0645\u0631\u062d\u0628\u0627 "
        u"(abc)!");
  });

  // 4: Mixed RTL-dominant BiDi.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetHorizontalAlignment(gfx::ALIGN_TO_HEAD);
    rt->SetText(
        u"\u05e9\u05dc\u05d5\u05dd Hello 123 (abc) \u05e2\u05d5\u05dc\u05dd!");
  });

  // 5: Ranged colors, bold, and underline across BiDi run boundaries.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetHorizontalAlignment(gfx::ALIGN_TO_HEAD);
    rt->SetText(
        u"LTR \u05e9\u05dc\u05d5\u05dd MID \u0645\u0631\u062d\u0628\u0627 END");
    rt->ApplyColor(SkColorSetRGB(0xC6, 0x28, 0x28), {0, 3});
    rt->ApplyColor(SkColorSetRGB(0x15, 0x65, 0xC0), {4, 8});
    rt->ApplyWeight(gfx::Font::Weight::BOLD, {4, 8});
    rt->ApplyColor(SkColorSetRGB(0x2E, 0x7D, 0x32), {9, 12});
    rt->ApplyStyle(gfx::TEXT_STYLE_UNDERLINE, true, {9, 12});
    rt->ApplyColor(SkColorSetRGB(0x6A, 0x1B, 0x9A), {13, 18});
  });

  static constexpr char16_t kBidiUrl[] =
      u"\u05d0\u05d1\u05d2.example.com/\u05d3\u05d4?a=1";

  // 6: `DIRECTIONALITY_FROM_TEXT` on BiDi URL.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetHorizontalAlignment(gfx::ALIGN_TO_HEAD);
    rt->SetDirectionalityMode(gfx::DIRECTIONALITY_FROM_TEXT);
    rt->SetText(kBidiUrl);
  });

  // 7: `DIRECTIONALITY_FORCE_LTR` on BiDi URL.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetHorizontalAlignment(gfx::ALIGN_TO_HEAD);
    rt->SetDirectionalityMode(gfx::DIRECTIONALITY_FORCE_LTR);
    rt->SetText(kBidiUrl);
  });

  // 8: `DIRECTIONALITY_FORCE_RTL` on BiDi URL.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetHorizontalAlignment(gfx::ALIGN_TO_HEAD);
    rt->SetDirectionalityMode(gfx::DIRECTIONALITY_FORCE_RTL);
    rt->SetText(kBidiUrl);
  });

  // 9: `DIRECTIONALITY_AS_URL` on BiDi URL.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetHorizontalAlignment(gfx::ALIGN_TO_HEAD);
    rt->SetDirectionalityMode(gfx::DIRECTIONALITY_AS_URL);
    rt->SetText(kBidiUrl);
  });

  // 10 & 11: LTR UI locale with default alignment on LTR and RTL text.
  {
    base::i18n::ScopedRTLForTesting ui_ltr(false);
    sheet->AddCell([](gfx::RenderText* rt) {
      rt->SetFontList(gfx::FontList("Arial, 15px"));
      rt->SetText(u"LTR UI default align (LTR text)");
    });
    sheet->AddCell([](gfx::RenderText* rt) {
      rt->SetFontList(gfx::FontList("Arial, 15px"));
      rt->SetText(u"\u05e9\u05dc\u05d5\u05dd LTR UI default");
    });
  }

  // 12 & 13: RTL UI locale with default alignment on LTR and RTL text.
  {
    base::i18n::ScopedRTLForTesting ui_rtl(true);
    sheet->AddCell([](gfx::RenderText* rt) {
      rt->SetFontList(gfx::FontList("Arial, 15px"));
      rt->SetText(u"RTL UI default align (LTR text)");
    });
    sheet->AddCell([](gfx::RenderText* rt) {
      rt->SetFontList(gfx::FontList("Arial, 15px"));
      rt->SetText(u"\u05e9\u05dc\u05d5\u05dd RTL UI default");
    });
  }

  // 14: Explicit `ALIGN_CENTER` on mixed BiDi.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    rt->SetText(u"Center \u05e9\u05dc\u05d5\u05dd 123");
  });

  // 15: Explicit `ALIGN_RIGHT` on mixed BiDi.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetHorizontalAlignment(gfx::ALIGN_RIGHT);
    rt->SetText(u"Right \u05e9\u05dc\u05d5\u05dd 123");
  });

  return sheet;
}

std::unique_ptr<View> BuildSelectionObscuredOffsetPane() {
  auto sheet = std::make_unique<RenderTextSheetView>(/*cols=*/2, /*rows=*/7,
                                                     gfx::Size{290, 40});

  // 0: Focused primary selection on LTR text.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->set_focused(true);
    rt->SetText(u"Select middle word here");
    rt->SelectRange({7, 18});
  });

  // 1: Focused primary selection on RTL Hebrew text.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->set_focused(true);
    rt->SetHorizontalAlignment(gfx::ALIGN_TO_HEAD);
    rt->SetText(
        u"\u05e9\u05dc\u05d5\u05dd \u05d4\u05e2\u05d5\u05dc\u05dd "
        u"\u05d4\u05d2\u05d3\u05d5\u05dc");
    rt->SelectRange({5, 10});
  });

  // 2: Focused selection crossing BiDi runs (discontinuous visual rects).
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->set_focused(true);
    rt->SetText(u"abc \u05e9\u05dc\u05d5\u05dd \u05e2\u05d5\u05dc\u05dd xyz");
    rt->SelectRange({2, 11});
  });

  // 3: Primary + secondary selections.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->set_focused(true);
    rt->SetText(u"First Second Third Fourth");
    rt->SelectRange({0, 5}, /*primary=*/true);
    rt->SelectRange({13, 18}, /*primary=*/false);
  });

  // 4: Translucent selection with `symmetric_selection_visual_bounds(false)`.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 14px"));
    rt->SetVerticalAlignment(gfx::ALIGN_TOP);
    rt->set_focused(true);
    rt->set_selection_background_focused_color(
        SkColorSetARGB(0x80, 0x00, 0x60, 0xFF));
    rt->set_symmetric_selection_visual_bounds(false);
    rt->SetText(u"Asymmetric translucent selection");
    rt->SelectRange({0, 22});
  });

  // 5: Translucent selection with `symmetric_selection_visual_bounds(true)`.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 14px"));
    rt->SetVerticalAlignment(gfx::ALIGN_TOP);
    rt->set_focused(true);
    rt->set_selection_background_focused_color(
        SkColorSetARGB(0x80, 0x00, 0x60, 0xFF));
    rt->set_symmetric_selection_visual_bounds(true);
    rt->SetText(u"Symmetric translucent selection");
    rt->SelectRange({0, 21});
  });

  // 6: `Draw(..., select_all=true)` while unfocused.
  sheet->AddCell(
      [](gfx::RenderText* rt) {
        rt->SetFontList(gfx::FontList("Arial, 15px"));
        rt->set_focused(false);
        rt->SetText(u"Draw with select_all=true");
      },
      {.select_all = true});

  // 7: Unfocused with `SelectRange()` (must not draw selection background).
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->set_focused(false);
    rt->SetText(u"Unfocused selection hidden");
    rt->SelectRange({0, 19});
  });

  // 8: Mid-ligature selection on Latin "fi" with underline.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Georgia, 26px"));
    rt->set_focused(true);
    rt->set_selection_color(SK_ColorRED);
    rt->SetStyle(gfx::TEXT_STYLE_UNDERLINE, true);
    rt->SetText(u"fi");
    rt->SelectRange({1, 2});
  });

  // 9: Mid-ligature selection on Arabic lam-alef with underline.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 26px"));
    rt->set_focused(true);
    rt->set_selection_color(SK_ColorRED);
    rt->SetStyle(gfx::TEXT_STYLE_UNDERLINE, true);
    rt->SetText(u"\u0644\u0627");
    rt->SelectRange({0, 1});
  });

  // 10: Obscured password text.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetObscured(true);
    rt->SetText(u"password123");
  });

  // 11: Obscured password with extra glyph spacing and revealed character.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetObscured(true);
    rt->SetObscuredGlyphSpacing(8);
    rt->SetText(u"password123");
    rt->SetObscuredRevealIndex(3);
  });

  // 12: Scrolled display offset with clipping enabled.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetText(u"0123456789 scrolled horizontally past left and right edges");
    rt->SetDisplayOffset(-55);
  });

  // 13: Scrolled display offset with `clip_to_display_rect(false)` overflowing
  // an inset `display_rect` cleanly into its margin.
  sheet->AddCell(
      [](gfx::RenderText* rt) {
        rt->SetFontList(gfx::FontList("Arial, 15px"));
        rt->set_clip_to_display_rect(false);
        rt->SetText(u"0123456789 unclipped offset sample");
        rt->SetDisplayOffset(-28);
      },
      {.horizontal_inset = 42});

  return sheet;
}

std::unique_ptr<View> BuildElidingAndTruncationPane() {
  auto sheet = std::make_unique<RenderTextSheetView>(/*cols=*/2, /*rows=*/7,
                                                     gfx::Size{220, 34});

  static constexpr char16_t kLongLtr[] =
      u"The quick brown fox jumps over the lazy dog";

  // 0: `NO_ELIDE` (clipped).
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetElideBehavior(gfx::NO_ELIDE);
    rt->SetText(kLongLtr);
  });

  // 1: `ELIDE_TAIL`.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetElideBehavior(gfx::ELIDE_TAIL);
    rt->SetText(kLongLtr);
  });

  // 2: `ELIDE_HEAD`.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetElideBehavior(gfx::ELIDE_HEAD);
    rt->SetText(kLongLtr);
  });

  // 3: `ELIDE_MIDDLE`.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetElideBehavior(gfx::ELIDE_MIDDLE);
    rt->SetText(kLongLtr);
  });

  // 4: `TRUNCATE`.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetElideBehavior(gfx::TRUNCATE);
    rt->SetText(kLongLtr);
  });

  // 5: `ELIDE_EMAIL` (username elided, domain preserved).
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetElideBehavior(gfx::ELIDE_EMAIL);
    rt->SetText(u"very.long.username.here@example.com");
  });

  // 6: `ELIDE_EMAIL` (both username and domain elided).
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetElideBehavior(gfx::ELIDE_EMAIL);
    rt->SetText(u"firstname.lastname@very.long.subdomain.example.org");
  });

  // 7: `ELIDE_TAIL` on RTL-leading mixed BiDi (trailing directional mark).
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetHorizontalAlignment(gfx::ALIGN_TO_HEAD);
    rt->SetElideBehavior(gfx::ELIDE_TAIL);
    rt->SetText(
        u"\u05e9\u05dc\u05d5\u05dd Hello world \u05e2\u05d5\u05dc\u05dd "
        u"extra trailing words");
  });

  // 8: `ELIDE_TAIL` on LTR-leading mixed BiDi.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetHorizontalAlignment(gfx::ALIGN_TO_HEAD);
    rt->SetElideBehavior(gfx::ELIDE_TAIL);
    rt->SetText(
        u"Prefix \u05e9\u05dc\u05d5\u05dd \u05e2\u05d5\u05dc\u05dd "
        u"\u05d1\u05d3\u05d9\u05e7\u05d4 trailing words");
  });

  // 9: Styled/colored text with `ELIDE_TAIL`.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetElideBehavior(gfx::ELIDE_TAIL);
    rt->SetText(kLongLtr);
    rt->ApplyColor(SkColorSetRGB(0xC6, 0x28, 0x28), {0, 9});
    rt->ApplyWeight(gfx::Font::Weight::BOLD, {4, 15});
    rt->ApplyColor(SkColorSetRGB(0x15, 0x65, 0xC0), {10, 25});
    rt->ApplyStyle(gfx::TEXT_STYLE_ITALIC, true, {10, 25});
  });

  // 10: Styled/colored text with `ELIDE_MIDDLE`.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetElideBehavior(gfx::ELIDE_MIDDLE);
    rt->SetText(kLongLtr);
    rt->ApplyColor(SkColorSetRGB(0x2E, 0x7D, 0x32), {0, 15});
    rt->ApplyColor(SkColorSetRGB(0x6A, 0x1B, 0x9A), {25, 43});
    rt->ApplyWeight(gfx::Font::Weight::BOLD, {25, 43});
  });

  // 11: Ranged `ApplyEliding()` (inline ellipsis).
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetText(u"Start hidden middle text End");
    rt->ApplyEliding(true, {6, 24});
  });

  // 12: `set_truncate_length()` hard limit.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->set_truncate_length(12);
    rt->SetText(u"Truncated at twelve characters");
  });

  // 13: Whitespace elision disabled on padded spaces overflowing the cell.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetElideBehavior(gfx::ELIDE_TAIL);
    rt->SetWhitespaceElision(false);
    rt->SetText(u"Hello                         World overflowing");
  });

  return sheet;
}

std::unique_ptr<View> BuildMultilineAndWrappingPane() {
  auto sheet = std::make_unique<RenderTextSheetView>(/*cols=*/2, /*rows=*/6,
                                                     gfx::Size{230, 76});

  static constexpr char16_t kLongWordText[] =
      u"Word Supercalifragilisticexpialidocious0123456789 end";

  // 0: `IGNORE_LONG_WORDS`.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 14px"));
    rt->SetMultiline(true);
    rt->SetVerticalAlignment(gfx::ALIGN_TOP);
    rt->SetWordWrapBehavior(gfx::IGNORE_LONG_WORDS);
    rt->SetText(kLongWordText);
  });

  // 1: `TRUNCATE_LONG_WORDS`.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 14px"));
    rt->SetMultiline(true);
    rt->SetVerticalAlignment(gfx::ALIGN_TOP);
    rt->SetWordWrapBehavior(gfx::TRUNCATE_LONG_WORDS);
    rt->SetText(kLongWordText);
  });

  // 2: `WRAP_LONG_WORDS`.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 14px"));
    rt->SetMultiline(true);
    rt->SetVerticalAlignment(gfx::ALIGN_TOP);
    rt->SetWordWrapBehavior(gfx::WRAP_LONG_WORDS);
    rt->SetText(kLongWordText);
  });

  // 3: Explicit \n and \r\n newlines with empty line.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 14px"));
    rt->SetMultiline(true);
    rt->SetVerticalAlignment(gfx::ALIGN_TOP);
    rt->SetText(u"Line one\n\nLine three\r\nLine four");
  });

  // 4: `SetMaxLines(2)` + `ELIDE_TAIL` (homogeneous).
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 14px"));
    rt->SetMultiline(true);
    rt->SetVerticalAlignment(gfx::ALIGN_TOP);
    rt->SetMaxLines(2);
    rt->SetElideBehavior(gfx::ELIDE_TAIL);
    rt->SetText(
        u"First line wraps into a second line and then overflows onto a "
        u"third and fourth line");
  });

  // 5: `SetMaxLines(2)` + `ELIDE_TAIL` with colors and bold.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 14px"));
    rt->SetMultiline(true);
    rt->SetVerticalAlignment(gfx::ALIGN_TOP);
    rt->SetMaxLines(2);
    rt->SetElideBehavior(gfx::ELIDE_TAIL);
    rt->SetText(
        u"Styled first line wraps into a second line and overflows onto more");
    rt->ApplyColor(SkColorSetRGB(0xC6, 0x28, 0x28), {0, 17});
    rt->ApplyWeight(gfx::Font::Weight::BOLD, {18, 42});
    rt->ApplyColor(SkColorSetRGB(0x15, 0x65, 0xC0), {18, 42});
  });

  // 6: `ALIGN_TOP` + `ALIGN_LEFT`.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 14px"));
    rt->SetMultiline(true);
    rt->SetVerticalAlignment(gfx::ALIGN_TOP);
    rt->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    rt->SetText(u"Top left line 1\nLine 2");
  });

  // 7: `ALIGN_MIDDLE` + `ALIGN_CENTER`.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 14px"));
    rt->SetMultiline(true);
    rt->SetVerticalAlignment(gfx::ALIGN_MIDDLE);
    rt->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    rt->SetText(u"Middle center line 1\nLine 2");
  });

  // 8: `ALIGN_BOTTOM` + `ALIGN_RIGHT`.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 14px"));
    rt->SetMultiline(true);
    rt->SetVerticalAlignment(gfx::ALIGN_BOTTOM);
    rt->SetHorizontalAlignment(gfx::ALIGN_RIGHT);
    rt->SetText(u"Bottom right line 1\nLine 2");
  });

  // 9: `SetMinLineHeight(28)`.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 14px"));
    rt->SetMultiline(true);
    rt->SetVerticalAlignment(gfx::ALIGN_TOP);
    rt->SetMinLineHeight(28);
    rt->SetText(u"Spaced line one\nSpaced line two");
  });

  // 10: Multiline BiDi / RTL wrapping.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 14px"));
    rt->SetMultiline(true);
    rt->SetVerticalAlignment(gfx::ALIGN_TOP);
    rt->SetHorizontalAlignment(gfx::ALIGN_TO_HEAD);
    rt->SetText(
        u"\u05e9\u05dc\u05d5\u05dd \u05e2\u05d5\u05dc\u05dd Hello world 123 "
        u"\u05d1\u05d3\u05d9\u05e7\u05d4 \u05d0\u05e8\u05d5\u05db\u05d4 "
        u"\u05dc\u05e9\u05d5\u05e8\u05d5\u05ea");
  });

  // 11: Multiline selection spanning two wrapped lines.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 14px"));
    rt->SetMultiline(true);
    rt->SetVerticalAlignment(gfx::ALIGN_TOP);
    rt->set_focused(true);
    rt->SetText(u"Multiline text selection spanning across two wrapped lines");
    rt->SelectRange({10, 42});
  });

  return sheet;
}

std::unique_ptr<View> BuildComplexScriptsAndEmojiPane() {
  auto sheet = std::make_unique<RenderTextSheetView>(/*cols=*/2, /*rows=*/5,
                                                     gfx::Size{290, 38});

  // 0: Devanagari complex shaping.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 16px"));
    rt->SetText(
        u"\u0928\u092e\u0938\u094d\u0924\u0947 "
        u"\u0926\u0941\u0928\u093f\u092f\u093e");
  });

  // 1: CJK (Japanese, Chinese, Korean).
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 16px"));
    rt->SetText(
        u"\u65e5\u672c\u8a9e\u30c6\u30b9\u30c8 \u4e2d\u6587 "
        u"\ud55c\uad6d\uc5b4");
  });

  // 2: Combining diacritics (decomposed accents).
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 16px"));
    rt->SetText(u"Z\u0075\u0308rich caf\u0065\u0301 \u0061\u0300\u0323");
  });

  // 3: Thai script with tone marks.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 16px"));
    rt->SetText(
        u"\u0e2a\u0e27\u0e31\u0e2a\u0e14\u0e35\u0e04\u0e23\u0e31\u0e1a "
        u"\u0e17\u0e14\u0e2a\u0e2d\u0e1a");
  });

  // 4: Color emoji, skin-tone modifier, and ZWJ sequences.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 18px"));
    rt->SetText(
        u"\U0001F600 \U0001F469\U0001F3FD\u200D\U0001F4BB "
        u"\U0001F468\u200D\U0001F469\u200D\U0001F467");
  });

  // 5: Regional indicator flags and keycap sequence.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 18px"));
    rt->SetText(u"\U0001F1FA\U0001F1F8 \U0001F1EF\U0001F1F5 1\uFE0F\u20E3");
  });

  // 6: VS-16 explicit emoji presentation.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 18px"));
    rt->SetText(u"\u2764\uFE0F \u2600\uFE0F \u2666\uFE0F \u00A9\uFE0F");
  });

  // 7: VS-15 explicit text presentation and bare text-default emoji.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 18px"));
    rt->SetText(u"\u2764\uFE0E \u2600\uFE0E \U0001F310\uFE0E | \u2764 \u2600");
  });

  // 8: Mixed Latin + CJK + Hebrew + Emoji with ranged colors.
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 16px"));
    rt->SetText(u"Hi \u65e5\u672c \u05e9\u05dc\u05d5\u05dd \U0001F600!");
    rt->ApplyColor(SkColorSetRGB(0xC6, 0x28, 0x28), {0, 2});
    rt->ApplyColor(SkColorSetRGB(0x15, 0x65, 0xC0), {3, 5});
    rt->ApplyColor(SkColorSetRGB(0x2E, 0x7D, 0x32), {6, 10});
  });

  // 9: Non-multiline control character rewriting (\t, \n, U+0001).
  sheet->AddCell([](gfx::RenderText* rt) {
    rt->SetFontList(gfx::FontList("Arial, 15px"));
    rt->SetText(u"A\tB\nC\u0001D");
  });

  return sheet;
}

std::unique_ptr<View> BuildPane(RenderTextShowcaseExample::Pane pane) {
  switch (pane) {
    case RenderTextShowcaseExample::Pane::kFontsAndStyles:
      return BuildFontsAndStylesPane();
    case RenderTextShowcaseExample::Pane::kColorsStrokeShadowsFade:
      return BuildColorsStrokeShadowsFadePane();
    case RenderTextShowcaseExample::Pane::kBidiAndDirectionality:
      return BuildBidiAndDirectionalityPane();
    case RenderTextShowcaseExample::Pane::kSelectionObscuredOffset:
      return BuildSelectionObscuredOffsetPane();
    case RenderTextShowcaseExample::Pane::kElidingAndTruncation:
      return BuildElidingAndTruncationPane();
    case RenderTextShowcaseExample::Pane::kMultilineAndWrapping:
      return BuildMultilineAndWrappingPane();
    case RenderTextShowcaseExample::Pane::kComplexScriptsAndEmoji:
      return BuildComplexScriptsAndEmojiPane();
  }
}

}  // namespace

// static
ExampleDescriptor RenderTextShowcaseExample::MakeDescriptor(Pane pane) {
  return ExampleDescriptor(
      ExampleTitle(std::string(PaneTitle(pane))),
      base::BindRepeating(
          [](Pane p) -> std::unique_ptr<ExampleBase> {
            return std::make_unique<RenderTextShowcaseExample>(p);
          },
          pane));
}

RenderTextShowcaseExample::RenderTextShowcaseExample(Pane pane) : pane_(pane) {}

RenderTextShowcaseExample::~RenderTextShowcaseExample() = default;

void RenderTextShowcaseExample::CreateExampleView(View* container) {
  container->SetLayoutManager(std::make_unique<FillLayout>());
  container->AddChildView(BuildPane(pane_));
}

}  // namespace views::examples
