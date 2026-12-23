// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/controls/label.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/format_macros.h"
#include "base/functional/bind.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/rtl.h"
#include "base/i18n/tag_converters.h"
#include "base/i18n/test/scoped_rtl_for_testing.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/platform/ax_platform_for_test.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/ui_base_switches.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/canvas_painter.h"
#include "ui/compositor/layer.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/test/event_generator.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/range/range.h"
#include "ui/gfx/render_text.h"
#include "ui/gfx/render_text_test_api.h"
#include "ui/gfx/text_constants.h"
#include "ui/gfx/text_elider.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/buildflags.h"
#include "ui/views/controls/base_control_test_widget.h"
#include "ui/views/controls/link.h"
#include "ui/views/layout/layout_types.h"
#include "ui/views/style/typography.h"
#include "ui/views/test/ax_event_counter.h"
#include "ui/views/test/focus_manager_test.h"
#include "ui/views/test/view_metadata_test_utils.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/views_features.h"
#include "ui/views/widget/unique_widget_ptr.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_utils.h"

using base::WideToUTF16;

namespace views {

namespace {

#if BUILDFLAG(IS_MAC)
const int kControlCommandModifier = ui::EF_COMMAND_DOWN;
#else
const int kControlCommandModifier = ui::EF_CONTROL_DOWN;
#endif

// All text sizing measurements (width and height) should be greater than this.
const int kMinTextDimension = 4;

class TestLabel : public Label {
  METADATA_HEADER(TestLabel, Label)

 public:
  TestLabel() : Label(u"TestLabel") { SizeToPreferredSize(); }

  TestLabel(const TestLabel&) = delete;
  TestLabel& operator=(const TestLabel&) = delete;

  int schedule_paint_count() const { return schedule_paint_count_; }

  void SimulatePaint() {
    SkBitmap bitmap;
    SkColor color = SK_ColorTRANSPARENT;
    Paint(PaintInfo::CreateRootPaintInfo(
        ui::CanvasPainter(&bitmap, bounds().size(), 1.f, color, false)
            .context(),
        bounds().size()));
  }

  // View:
  void OnDidSchedulePaint(const gfx::Rect& r) override {
    ++schedule_paint_count_;
    Label::OnDidSchedulePaint(r);
  }

 private:
  int schedule_paint_count_ = 0;
};

BEGIN_METADATA(TestLabel)
END_METADATA

std::u16string GetClipboardText(ui::ClipboardBuffer clipboard_buffer) {
  return ui::clipboard_test_util::ReadText(ui::Clipboard::GetForCurrentThread(),
                                           clipboard_buffer,
                                           /* data_dst = */ nullptr);
}

// Makes an RTL string by mapping 0..6 to [א,ב,ג,ד,ה,ו,ז].
std::u16string ToRTL(const std::string& ascii) {
  std::u16string rtl;
  for (char c : ascii) {
    if (c >= '0' && c <= '6') {
      rtl += static_cast<char16_t>(u'א' + (c - '0'));
    } else {
      rtl += static_cast<char16_t>(c);
    }
  }
  return rtl;
}

ui::AXNodeData GetAccessibleNodeData(const Label& label) {
  ui::AXNodeData node_data;
  label.GetViewAccessibility().GetAccessibleNodeData(&node_data);
  return node_data;
}

std::u16string ObscuredText(size_t length) {
  return std::u16string(length, gfx::RenderText::kPasswordReplacementChar);
}

void ExpectAccessibleState(const Label& label,
                           bool is_protected,
                           std::u16string_view expected_name) {
  const ui::AXNodeData node_data = GetAccessibleNodeData(label);
  EXPECT_EQ(is_protected, node_data.HasState(ax::mojom::State::kProtected));
  EXPECT_EQ(expected_name,
            node_data.GetString16Attribute(ax::mojom::StringAttribute::kName));
}

#if BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)
void ExpectObscuredWordOffsetsEmpty(const Label& label) {
  const ui::AXNodeData node_data = GetAccessibleNodeData(label);
  EXPECT_FALSE(
      node_data
          .GetIntListAttribute(ax::mojom::IntListAttribute::kCharacterOffsets)
          .empty());
  EXPECT_FALSE(
      node_data.HasIntListAttribute(ax::mojom::IntListAttribute::kWordStarts));
  EXPECT_FALSE(
      node_data.HasIntListAttribute(ax::mojom::IntListAttribute::kWordEnds));
}
#endif  // BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)

}  // namespace

class LabelTest : public test::BaseControlTestWidget {
 public:
  LabelTest() = default;
  LabelTest(const LabelTest&) = delete;
  LabelTest& operator=(const LabelTest&) = delete;
  ~LabelTest() override = default;

  void MockAXModeAdded() {
    ui::AXMode mode =
        ui::AXPlatformForTest::GetInstance().GetAccessibilityMode();
    widget()->OnAXModeAdded(mode);
  }

  void TearDown() override {
    label_ = nullptr;
    test::BaseControlTestWidget::TearDown();
  }

 protected:
  void CreateWidgetContent(View* container) override {
    label_ = container->AddChildView(std::make_unique<Label>());
  }

  Label* label() { return label_; }

 private:
  raw_ptr<Label> label_ = nullptr;
};

// Test fixture for text selection related tests.
class LabelSelectionTest : public LabelTest {
 public:
  // Alias this long identifier for more readable tests.
  static constexpr bool kExtends =
      gfx::RenderText::kDragToEndIfOutsideVerticalBounds;

  // Some tests use cardinal directions to index an array of points above and
  // below the label in either visual direction.
  enum { NW, NORTH, NE, SE, SOUTH, SW };

  LabelSelectionTest() = default;

  LabelSelectionTest(const LabelSelectionTest&) = delete;
  LabelSelectionTest& operator=(const LabelSelectionTest&) = delete;

  // LabelTest overrides:
  void SetUp() override {
    LabelTest::SetUp();
    event_generator_ =
        std::make_unique<ui::test::EventGenerator>(GetRootWindow(widget()));
  }

 protected:
  View* GetFocusedView() {
    return widget()->GetFocusManager()->GetFocusedView();
  }

  void PerformMousePress(const gfx::Point& point) {
    ui::MouseEvent pressed_event = ui::MouseEvent(
        ui::EventType::kMousePressed, point, point, ui::EventTimeForNow(),
        ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
    label()->OnMousePressed(pressed_event);
  }

  void PerformMouseRelease(const gfx::Point& point) {
    ui::MouseEvent released_event = ui::MouseEvent(
        ui::EventType::kMouseReleased, point, point, ui::EventTimeForNow(),
        ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
    label()->OnMouseReleased(released_event);
  }

  void PerformClick(const gfx::Point& point) {
    PerformMousePress(point);
    PerformMouseRelease(point);
  }

  void PerformMouseDragTo(const gfx::Point& point) {
    ui::MouseEvent drag(ui::EventType::kMouseDragged, point, point,
                        ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0);
    label()->OnMouseDragged(drag);
  }

  // Used to force layout on the underlying RenderText instance.
  void SimulatePaint() {
    gfx::Canvas canvas;
    label()->OnPaint(&canvas);
  }

  gfx::Point GetCursorPoint(uint32_t index) {
    SimulatePaint();
    gfx::RenderText* render_text =
        label()->GetRenderTextForSelectionController();

    // For single-line text, use the glyph bounds since it gives a better
    // representation of the midpoint between glyphs when considering selection.
    // TODO(crbug.com/40321377): Add multiline support to GetCursorBounds(...).
    if (!render_text->multiline()) {
      return render_text
          ->GetCursorBounds(gfx::SelectionModel(index, gfx::CURSOR_FORWARD),
                            true)
          .left_center();
    }

    // Otherwise, GetCursorBounds() will give incorrect results. Multiline
    // editing is not supported (http://crbug.com/248597) so there hasn't been
    // a need to draw a cursor. Instead, derive a point from the selection
    // bounds, which always rounds up to an integer after the end of a glyph.
    // This rounding differs to the glyph bounds, which rounds to nearest
    // integer. See http://crbug.com/735346.
    auto bounds = render_text->GetSubstringBounds({index, index + 1});
    DCHECK_EQ(1u, bounds.size());

    const bool rtl =
        render_text->GetDisplayTextDirection() == base::i18n::RIGHT_TO_LEFT;
    // Return Point corresponding to the leading edge of the character.
    return rtl ? bounds[0].right_center() + gfx::Vector2d(-1, 0)
               : bounds[0].left_center() + gfx::Vector2d(1, 0);
  }

  size_t GetLineCount() {
    SimulatePaint();
    return label()->GetRenderTextForSelectionController()->GetNumLines();
  }

  std::u16string_view GetSelectedText() { return label()->GetSelectedText(); }

  ui::test::EventGenerator* event_generator() { return event_generator_.get(); }

  bool IsMenuCommandEnabled(int command_id) {
    return label()->IsCommandIdEnabled(command_id);
  }

 private:
  std::unique_ptr<ui::test::EventGenerator> event_generator_;
};

TEST_F(LabelTest, Metadata) {
  // Calling SetMultiLine() will DCHECK unless the label is in multi-line mode.
  label()->SetMultiLine(true);
  test::TestViewMetadata(label());
}

TEST_F(LabelTest, FontPropertySymbol) {
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  // On linux, the fonts are mocked with a custom FontConfig. The "Courier New"
  // family name is mapped to Cousine-Regular.ttf (see: $build/test_fonts/*).
  std::string font_name("Courier New");
#else
  std::string font_name("symbol");
#endif
  gfx::Font font(font_name, 26);
  label()->SetFontList(gfx::FontList(font));
  gfx::Font font_used = label()->font_list().GetPrimaryFont();
  EXPECT_EQ(font_name, font_used.GetFontName());
  EXPECT_EQ(26, font_used.GetFontSize());
}

TEST_F(LabelTest, FontPropertyArial) {
  std::string font_name("arial");
  gfx::Font font(font_name, 30);
  label()->SetFontList(gfx::FontList(font));
  gfx::Font font_used = label()->font_list().GetPrimaryFont();
  EXPECT_EQ(font_name, font_used.GetFontName());
  EXPECT_EQ(30, font_used.GetFontSize());
}

TEST_F(LabelTest, TextProperty) {
  std::u16string test_text(u"A random string.");
  label()->SetText(test_text);
  EXPECT_EQ(test_text, label()->GetText());
}

TEST_F(LabelTest, TextStyleProperty) {
  label()->SetTextStyle(views::style::STYLE_DISABLED);
  EXPECT_EQ(views::style::STYLE_DISABLED, label()->GetTextStyle());
}

TEST_F(LabelTest, ColorProperty) {
  SkColor color = SkColorSetARGB(20, 40, 10, 5);
  label()->SetAutoColorReadabilityEnabled(false);
  label()->SetEnabledColor(color);
  EXPECT_EQ(color, label()->GetEnabledColor());
}

TEST_F(LabelTest, ColorPropertyOnEnabledColorIdChange) {
  const auto color = label()->GetWidget()->GetColorProvider()->GetColor(
      ui::kColorPrimaryForeground);
  label()->SetAutoColorReadabilityEnabled(false);
  label()->SetEnabledColor(ui::kColorPrimaryForeground);
  EXPECT_EQ(color, label()->GetEnabledColor());

  // Update the enabled id and verify the actual enabled color is updated to
  // reflect the color id change. Regression test case for: b/262402965.
  label()->SetEnabledColor(ui::kColorAccent);
  EXPECT_EQ(
      label()->GetWidget()->GetColorProvider()->GetColor(ui::kColorAccent),
      label()->GetEnabledColor());
}

TEST_F(LabelTest, BackgroundColor) {
  // The correct default background color is set.
  EXPECT_EQ(widget()->GetColorProvider()->GetColor(ui::kColorDialogBackground),
            label()->GetBackgroundColor());

  label()->SetBackgroundColor(SK_ColorBLUE);
  EXPECT_EQ(SK_ColorBLUE, label()->GetBackgroundColor());
}

TEST_F(LabelTest, BackgroundColorId) {
  // The correct default background color is set.
  EXPECT_EQ(widget()->GetColorProvider()->GetColor(ui::kColorDialogBackground),
            label()->GetBackgroundColor());

  label()->SetBackgroundColor(ui::kColorAlertHighSeverity);
  EXPECT_EQ(widget()->GetColorProvider()->GetColor(ui::kColorAlertHighSeverity),
            label()->GetBackgroundColor());

  // Use SkColor instead of ColorId.
  label()->SetBackgroundColor(SK_ColorBLUE);
  EXPECT_EQ(SK_ColorBLUE, label()->GetBackgroundColor());
}

TEST_F(LabelTest, AlignmentProperty) {
  const bool was_rtl = base::i18n::IsRTL();

  for (size_t i = 0; i < 2; ++i) {
    // Toggle the application default text direction (to try each direction).
    base::i18n::ScopedRTLForTesting scoped_rtl(!base::i18n::IsRTL());
    bool reverse_alignment = base::i18n::IsRTL();

    // The alignment should be flipped in RTL UI.
    label()->SetHorizontalAlignment(gfx::ALIGN_RIGHT);
    EXPECT_EQ(reverse_alignment ? gfx::ALIGN_LEFT : gfx::ALIGN_RIGHT,
              label()->GetHorizontalAlignment());
    label()->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    EXPECT_EQ(reverse_alignment ? gfx::ALIGN_RIGHT : gfx::ALIGN_LEFT,
              label()->GetHorizontalAlignment());
    label()->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    EXPECT_EQ(gfx::ALIGN_CENTER, label()->GetHorizontalAlignment());

    for (size_t j = 0; j < 2; ++j) {
      label()->SetHorizontalAlignment(gfx::ALIGN_TO_HEAD);
      const bool rtl = j == 0;
      label()->SetText(rtl ? u"\x5d0" : u"A");
      EXPECT_EQ(gfx::ALIGN_TO_HEAD, label()->GetHorizontalAlignment());
    }
  }

  EXPECT_EQ(was_rtl, base::i18n::IsRTL());
}

TEST_F(LabelTest, MinimumSizeRespectsLineHeight) {
  std::u16string text(u"This is example text.");
  label()->SetText(text);

  const gfx::Size minimum_size = label()->GetMinimumSize();
  const int expected_height = minimum_size.height() + 10;
  label()->SetLineHeight(expected_height);
  EXPECT_EQ(expected_height, label()->GetMinimumSize().height());
}

TEST_F(LabelTest, MinimumSizeRespectsLineHeightMultiline) {
  std::u16string text(u"This is example text.");
  label()->SetText(text);
  label()->SetMultiLine(true);

  const gfx::Size minimum_size = label()->GetMinimumSize();
  const int expected_height = minimum_size.height() + 10;
  label()->SetLineHeight(expected_height);
  EXPECT_EQ(expected_height, label()->GetMinimumSize().height());
}

TEST_F(LabelTest, MinimumSizeRespectsLineHeightWithInsets) {
  std::u16string text(u"This is example text.");
  label()->SetText(text);

  const gfx::Size minimum_size = label()->GetMinimumSize();
  int expected_height = minimum_size.height() + 10;
  label()->SetLineHeight(expected_height);
  constexpr auto kInsets = gfx::Insets::TLBR(2, 3, 4, 5);
  expected_height += kInsets.height();
  label()->SetBorder(CreateEmptyBorder(kInsets));
  EXPECT_EQ(expected_height, label()->GetMinimumSize().height());
}

TEST_F(LabelTest, MinimumSizeRespectsLineHeightMultilineWithInsets) {
  std::u16string text(u"This is example text.");
  label()->SetText(text);
  label()->SetMultiLine(true);

  const gfx::Size minimum_size = label()->GetMinimumSize();
  int expected_height = minimum_size.height() + 10;
  label()->SetLineHeight(expected_height);
  constexpr auto kInsets = gfx::Insets::TLBR(2, 3, 4, 5);
  expected_height += kInsets.height();
  label()->SetBorder(CreateEmptyBorder(kInsets));
  EXPECT_EQ(expected_height, label()->GetMinimumSize().height());
}

TEST_F(LabelTest, ElideBehavior) {
  std::u16string text(u"This is example text.");
  label()->SetText(text);
  EXPECT_EQ(gfx::ELIDE_TAIL, label()->GetElideBehavior());
  gfx::Size size = label()->GetPreferredSize({});
  label()->SetBoundsRect(gfx::Rect(size));
  EXPECT_EQ(text, label()->GetDisplayTextForTesting());

  size.set_width(size.width() / 2);
  label()->SetBoundsRect(gfx::Rect(size));
  EXPECT_GT(text.size(), label()->GetDisplayTextForTesting().size());

  label()->SetElideBehavior(gfx::NO_ELIDE);
  EXPECT_EQ(text, label()->GetDisplayTextForTesting());
}

// Test the minimum width of a Label is correct depending on its ElideBehavior,
// including |gfx::NO_ELIDE|.
TEST_F(LabelTest, ElideBehaviorMinimumWidth) {
  std::u16string text(u"This is example text.");
  label()->SetText(text);

  // Default should be |gfx::ELIDE_TAIL|.
  EXPECT_EQ(gfx::ELIDE_TAIL, label()->GetElideBehavior());
  gfx::Size size = label()->GetMinimumSize();
  // Elidable labels have a minimum width that fits |gfx::kEllipsisUTF16|.
  EXPECT_EQ(gfx::Canvas::GetStringWidth(std::u16string(gfx::kEllipsisUTF16),
                                        label()->font_list()),
            size.width());
  label()->SetSize(label()->GetMinimumSize());
  EXPECT_GT(text.length(), label()->GetDisplayTextForTesting().length());

  // Truncated labels can take up the size they are given, but not exceed that
  // if the text can't fit.
  label()->SetElideBehavior(gfx::TRUNCATE);
  label()->SetSize(gfx::Size(10, 10));
  size = label()->GetMinimumSize();
  EXPECT_LT(size.width(), label()->size().width());
  EXPECT_GT(text.length(), label()->GetDisplayTextForTesting().length());

  // Non-elidable single-line labels should take up their full text size, since
  // this behavior implies the text should not be cut off.
  EXPECT_FALSE(label()->GetMultiLine());
  label()->SetElideBehavior(gfx::NO_ELIDE);
  size = label()->GetMinimumSize();
  EXPECT_EQ(text.length(), label()->GetDisplayTextForTesting().length());

  label()->SetSize(label()->GetMinimumSize());
  EXPECT_EQ(text, label()->GetDisplayTextForTesting());
}

TEST_F(LabelTest, SetBorderUpdatesElidedDisplayText) {
  label()->SetText(u"This is example text.");
  label()->SetElideBehavior(gfx::ELIDE_TAIL);
  label()->SizeToPreferredSize();

  const std::u16string full_text(label()->GetDisplayTextForTesting());
  ASSERT_EQ(label()->GetText(), full_text);
  EXPECT_TRUE(label()->GetTooltipText().empty());

  int truncation_callback_count = 0;
  label()->AddDisplayTextTruncationCallback(
      base::BindRepeating([](int* count, Label*) { ++*count; },
                          base::Unretained(&truncation_callback_count)));

  const int width = label()->width();
  ASSERT_GT(width, 24);
  label()->SetBorder(CreateEmptyBorder(gfx::Insets::TLBR(0, 0, 0, width - 24)));
  ASSERT_EQ(24, label()->GetContentsBounds().width());
  EXPECT_NE(full_text, label()->GetDisplayTextForTesting());
  EXPECT_EQ(full_text, label()->GetTooltipText());
  EXPECT_EQ(1, truncation_callback_count);

  label()->SetBorder(CreateEmptyBorder(gfx::Insets::TLBR(0, width, 0, 0)));
  ASSERT_EQ(0, label()->GetContentsBounds().width());
  EXPECT_TRUE(label()->GetDisplayTextForTesting().empty());
  EXPECT_EQ(full_text, label()->GetTooltipText());
  EXPECT_EQ(2, truncation_callback_count);

  label()->SetBorder(nullptr);
  EXPECT_EQ(full_text, label()->GetDisplayTextForTesting());
  EXPECT_TRUE(label()->GetTooltipText().empty());
  EXPECT_EQ(3, truncation_callback_count);
}

TEST_F(LabelTest, MultiLineProperty) {
  EXPECT_FALSE(label()->GetMultiLine());
  label()->SetMultiLine(true);
  EXPECT_TRUE(label()->GetMultiLine());
  label()->SetMultiLine(false);
  EXPECT_FALSE(label()->GetMultiLine());
}

TEST_F(LabelTest, ObscuredProperty) {
  std::u16string test_text(u"Password!");
  label()->SetText(test_text);
  label()->SizeToPreferredSize();

  // The text should be unobscured by default.
  EXPECT_FALSE(label()->GetObscured());
  EXPECT_EQ(test_text, label()->GetDisplayTextForTesting());
  EXPECT_EQ(test_text, label()->GetText());

  label()->SetObscured(true);
  label()->SizeToPreferredSize();
  EXPECT_TRUE(label()->GetObscured());
  EXPECT_EQ(std::u16string(test_text.size(),
                           gfx::RenderText::kPasswordReplacementChar),
            label()->GetDisplayTextForTesting());
  EXPECT_EQ(test_text, label()->GetText());

  label()->SetText(test_text + test_text);
  label()->SizeToPreferredSize();
  EXPECT_EQ(std::u16string(test_text.size() * 2,
                           gfx::RenderText::kPasswordReplacementChar),
            label()->GetDisplayTextForTesting());
  EXPECT_EQ(test_text + test_text, label()->GetText());

  label()->SetObscured(false);
  label()->SizeToPreferredSize();
  EXPECT_FALSE(label()->GetObscured());
  EXPECT_EQ(test_text + test_text, label()->GetDisplayTextForTesting());
  EXPECT_EQ(test_text + test_text, label()->GetText());
}

TEST_F(LabelTest, ObscuredSurrogatePair) {
  // 'MUSICAL SYMBOL G CLEF': represented in UTF-16 as two characters
  // forming the surrogate pair 0x0001D11E.
  const std::u16string kTestText = u"𝄞";
  label()->SetText(kTestText);
  label()->SetObscured(true);
  label()->SizeToPreferredSize();
  EXPECT_EQ(std::u16string(1, gfx::RenderText::kPasswordReplacementChar),
            label()->GetDisplayTextForTesting());
  EXPECT_EQ(kTestText, label()->GetText());
}

TEST_F(LabelTest, MultilinePreferredSizeWithConstraintTest) {
  label()->SetText(u"This is an example.");

  const gfx::Size single_line_size =
      label()->GetPreferredSize({/* Unbounded */});

  // Test the preferred size when the label is not yet laid out.
  label()->SetMultiLine(true);
  const gfx::Size multi_line_size_unbounded =
      label()->GetPreferredSize({/* Unbounded */});
  EXPECT_EQ(single_line_size, multi_line_size_unbounded);

  const gfx::Size multi_line_size_bounded = label()->GetPreferredSize(
      {single_line_size.width() / 2, {/* Unbounded */}});
  EXPECT_GT(multi_line_size_unbounded.width(), multi_line_size_bounded.width());
  EXPECT_LT(multi_line_size_unbounded.height(),
            multi_line_size_bounded.height());

  // Test the preferred size after the label is laid out.
  // GetPreferredSize(SizeBounds) should ignore the existing bounds.
  const int layout_width = multi_line_size_unbounded.width() / 3;
  label()->SetBounds(0, 0, layout_width,
                     label()->GetHeightForWidth(layout_width));
  const gfx::Size multi_line_size_unbounded2 =
      label()->GetPreferredSize({/* Unbounded */});
  const gfx::Size multi_line_size_bounded2 = label()->GetPreferredSize(
      {single_line_size.width() / 2, {/* Unbounded */}});
  EXPECT_EQ(multi_line_size_unbounded, multi_line_size_unbounded2);
  EXPECT_EQ(multi_line_size_bounded, multi_line_size_bounded2);
}

TEST_F(LabelTest, SingleLineGetHeightForWidth) {
  // Even an empty label should take one line worth of height.
  const int line_height = label()->GetLineHeight();
  EXPECT_EQ(line_height, label()->GetHeightForWidth(100));

  // Given any amount of width, the label should take one line.
  label()->SetText(u"This is an example.");
  const int width = label()->GetPreferredSize({}).width();
  EXPECT_EQ(line_height, label()->GetHeightForWidth(width));
  EXPECT_EQ(line_height, label()->GetHeightForWidth(width * 2));
  EXPECT_EQ(line_height, label()->GetHeightForWidth(width / 2));
  EXPECT_EQ(line_height, label()->GetHeightForWidth(0));
}

TEST_F(LabelTest, MultiLineGetHeightForWidth) {
  // Even an empty label should take one line worth of height.
  label()->SetMultiLine(true);
  const int line_height = label()->GetLineHeight();
  EXPECT_EQ(line_height, label()->GetHeightForWidth(100));

  // Given its preferred width or more, the label should take one line.
  label()->SetText(u"This is an example.");
  const int width = label()->GetPreferredSize({}).width();
  EXPECT_EQ(line_height, label()->GetHeightForWidth(width));
  EXPECT_EQ(line_height, label()->GetHeightForWidth(width * 2));

  // Given too little width, the required number of lines should increase.
  // Linebreaking will affect this, so sanity-checks are sufficient.
  const int height_for_half_width = label()->GetHeightForWidth(width / 2);
  EXPECT_GT(height_for_half_width, line_height);
  EXPECT_GT(label()->GetHeightForWidth(width / 4), height_for_half_width);
}

// Runs tooltip tests with and without features::kLabelDefaultTooltipFastPath.
class LabelTooltipTest : public LabelTest,
                         public testing::WithParamInterface<bool> {
 public:
  LabelTooltipTest() {
    feature_list_.InitWithFeatureState(features::kLabelDefaultTooltipFastPath,
                                       IsLabelDefaultTooltipFastPathEnabled());
  }

  bool IsLabelDefaultTooltipFastPathEnabled() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All, LabelTooltipTest, testing::Bool());

TEST_P(LabelTooltipTest, TooltipProperty) {
  label()->SetText(u"My cool string.");

  // Initially, label has no bounds, its text does not fit, and therefore its
  // text should be returned as the tooltip text.
  EXPECT_EQ(label()->GetText(), label()->GetTooltipText());

  // While tooltip handling is disabled, GetTooltipText() should fail.
  label()->SetHandlesTooltips(false);
  EXPECT_TRUE(label()->GetTooltipText().empty());
  label()->SetHandlesTooltips(true);

  // When set, custom tooltip text should be returned instead of the label's
  // text.
  std::u16string tooltip_text(u"The tooltip!");
  label()->SetCustomTooltipText(tooltip_text);
  EXPECT_EQ(tooltip_text, label()->GetTooltipText());

  // While tooltip handling is disabled, GetTooltipText() should fail.
  label()->SetHandlesTooltips(false);
  EXPECT_TRUE(label()->GetTooltipText().empty());
  label()->SetHandlesTooltips(true);

  // When the tooltip text is set to an empty string, the original behavior is
  // restored.
  label()->SetCustomTooltipText(std::u16string());
  EXPECT_EQ(label()->GetText(), label()->GetTooltipText());

  // While tooltip handling is disabled, GetTooltipText() should fail.
  label()->SetHandlesTooltips(false);
  EXPECT_TRUE(label()->GetTooltipText().empty());
  label()->SetHandlesTooltips(true);

  // Make the label big enough to hold the text
  // and expect there to be no tooltip.
  label()->SetBounds(0, 0, 1000, 40);
  EXPECT_TRUE(label()->GetTooltipText().empty());

  // Shrinking the single-line label's height shouldn't trigger a tooltip.
  label()->SetBounds(
      0, 0, 1000, label()->GetPreferredSize(SizeBounds(1000, {})).height() / 2);
  EXPECT_TRUE(label()->GetTooltipText().empty());

  // Verify that explicitly set tooltip text is shown, regardless of size.
  label()->SetCustomTooltipText(tooltip_text);
  EXPECT_EQ(tooltip_text, label()->GetTooltipText());
  // Clear out the explicitly set tooltip text.
  label()->SetCustomTooltipText(std::u16string());

  // Shrink the bounds and the tooltip should come back.
  label()->SetBounds(0, 0, 10, 10);
  EXPECT_FALSE(label()->GetTooltipText().empty());

  // Make the label obscured and there is no tooltip.
  label()->SetObscured(true);
  EXPECT_TRUE(label()->GetTooltipText().empty());

  // Obscuring the text shouldn't permanently clobber the tooltip.
  label()->SetObscured(false);
  EXPECT_FALSE(label()->GetTooltipText().empty());

  // Making the label multiline shouldn't eliminate the tooltip.
  label()->SetMultiLine(true);
  EXPECT_FALSE(label()->GetTooltipText().empty());
  // Expanding the multiline label bounds should eliminate the tooltip.
  label()->SetBounds(0, 0, 1000, 1000);
  EXPECT_TRUE(label()->GetTooltipText().empty());

  // Verify that setting the tooltip still shows it.
  label()->SetCustomTooltipText(tooltip_text);
  EXPECT_EQ(tooltip_text, label()->GetTooltipText());
  // Clear out the tooltip.
  label()->SetCustomTooltipText(std::u16string());
}

TEST_P(LabelTooltipTest, TooltipWithZeroContentWidth) {
  // A single-line label with text and no bounds uses its text as tooltip.
  label()->SetText(u"My cool string.");
  ASSERT_TRUE(label()->bounds().IsEmpty());
  EXPECT_EQ(label()->GetText(), label()->GetTooltipText());

  // Changing the text updates the tooltip.
  label()->SetText(u"Another string.");
  EXPECT_EQ(label()->GetText(), label()->GetTooltipText());

  // Zero width with non-zero height.
  label()->SetBounds(0, 0, 0, 40);
  EXPECT_EQ(label()->GetText(), label()->GetTooltipText());

  // Zero content width due to insets.
  label()->SetBorder(CreateEmptyBorder(gfx::Insets::TLBR(0, 5, 0, 5)));
  label()->SetBounds(0, 0, 10, 40);
  ASSERT_EQ(0, label()->GetContentsBounds().width());
  EXPECT_EQ(label()->GetText(), label()->GetTooltipText());

  // An obscured label has no tooltip.
  label()->SetObscured(true);
  EXPECT_TRUE(label()->GetTooltipText().empty());
  label()->SetObscured(false);
  EXPECT_EQ(label()->GetText(), label()->GetTooltipText());

  // A label with empty text has no tooltip.
  label()->SetText(std::u16string());
  EXPECT_TRUE(label()->GetTooltipText().empty());

  // Making the label wide enough eliminates the tooltip.
  label()->SetText(u"My cool string.");
  EXPECT_EQ(label()->GetText(), label()->GetTooltipText());
  label()->SetBounds(0, 0, 1000, 40);
  EXPECT_TRUE(label()->GetTooltipText().empty());
}

// Behavior change with kLabelDefaultTooltipFastPath: a multi-line label with
// zero content width uses its text as tooltip, since none of it is visible.
// Without the fast path, the text is considered to fit if the label is at least
// one line tall.
TEST_P(LabelTooltipTest, TooltipOfMultiLineLabelWithZeroContentWidth) {
  label()->SetMultiLine(true);
  label()->SetText(u"My cool string.");
  label()->SetBounds(0, 0, 0, 1000);
  if (IsLabelDefaultTooltipFastPathEnabled()) {
    EXPECT_EQ(label()->GetText(), label()->GetTooltipText());
  } else {
    EXPECT_TRUE(label()->GetTooltipText().empty());
  }
}

// Behavior change with kLabelDefaultTooltipFastPath: a label with empty text
// is never a tooltip handler, which lets its parent's tooltip show. Without the
// fast path, a label with empty text whose text size exceeds its contents
// (here, a multi-line label shorter than a line) is a tooltip handler with an
// empty tooltip, which hides its parent's tooltip.
TEST_P(LabelTooltipTest, TooltipHandlerOfLabelWithEmptyText) {
  label()->SetMultiLine(true);
  label()->SetBounds(0, 0, 100, 2);
  ASSERT_TRUE(label()->GetText().empty());
  EXPECT_TRUE(label()->GetTooltipText().empty());
  if (IsLabelDefaultTooltipFastPathEnabled()) {
    EXPECT_FALSE(label()->GetTooltipHandlerForPoint(gfx::Point(1, 1)));
  } else {
    EXPECT_EQ(label(), label()->GetTooltipHandlerForPoint(gfx::Point(1, 1)));
  }
}

// Behavior change with kLabelDefaultTooltipFastPath: a label with zero content
// width uses its text as tooltip even if the text renders with zero width.
// Without the fast path, the text is considered to fit.
TEST_P(LabelTooltipTest, TooltipOfZeroWidthTextWithZeroContentWidth) {
  label()->SetText(u"\u200B");  // Zero-width space.
  ASSERT_TRUE(label()->bounds().IsEmpty());
  if (IsLabelDefaultTooltipFastPathEnabled()) {
    EXPECT_EQ(label()->GetText(), label()->GetTooltipText());
  } else {
    EXPECT_TRUE(label()->GetTooltipText().empty());
  }
}

// Tests the default tooltip of labels whose displayed text differs from their
// text.
TEST_P(LabelTooltipTest, DefaultTooltipText) {
  const std::u16string kLongText =
      u"A string that's long enough to exceed the maximum width";
  label()->SetMaximumWidthSingleLine(50);
  label()->SetText(kLongText);

  // Not laid out yet: the tooltip isn't elided.
  ASSERT_TRUE(label()->bounds().IsEmpty());
  EXPECT_EQ(kLongText, label()->GetTooltipText());

  // Laid out narrower than the text: the tooltip isn't elided.
  label()->SetBounds(0, 0, 20, 20);
  EXPECT_EQ(kLongText, label()->GetTooltipText());

  // Changing the text updates the tooltip.
  const std::u16string kOtherLongText =
      u"Another string that's long enough to exceed the maximum width";
  label()->SetText(kOtherLongText);
  EXPECT_EQ(kOtherLongText, label()->GetTooltipText());

  // Control characters aren't replaced.
  Label label_with_newline(u"Line 1\nLine 2");
  EXPECT_EQ(u"Line 1\nLine 2", label_with_newline.GetTooltipText());
}

// Tests the default accessible name of labels whose displayed text differs from
// their text, including after clearing a custom accessible name.
TEST_P(LabelTooltipTest, DefaultAccessibleName) {
  const std::u16string kLongText =
      u"A string that's long enough to exceed the maximum width";
  label()->SetMaximumWidthSingleLine(50);
  label()->SetText(kLongText);

  // Not laid out yet: clearing a custom accessible name reverts to the full
  // text.
  ASSERT_TRUE(label()->bounds().IsEmpty());
  label()->GetViewAccessibility().SetName(u"Custom");
  EXPECT_EQ(u"Custom", label()->GetViewAccessibility().GetCachedName());
  // The tooltip is the accessible description when it differs from the name.
  EXPECT_EQ(kLongText, label()->GetViewAccessibility().GetCachedDescription());
  label()->GetViewAccessibility().SetName(u"");
  EXPECT_EQ(kLongText, label()->GetViewAccessibility().GetCachedName());
  // No accessible description when the accessible name matches the tooltip.
  EXPECT_TRUE(label()->GetViewAccessibility().GetCachedDescription().empty());

  // Laid out narrower than the text: clearing a custom accessible name reverts
  // to the full text rather than the elided display text.
  label()->SetBounds(0, 0, 20, 20);
  label()->GetViewAccessibility().SetName(u"Custom");
  EXPECT_EQ(u"Custom", label()->GetViewAccessibility().GetCachedName());
  // The tooltip is the accessible description when it differs from the name.
  EXPECT_EQ(kLongText, label()->GetViewAccessibility().GetCachedDescription());
  label()->GetViewAccessibility().SetName(u"");
  EXPECT_EQ(kLongText, label()->GetViewAccessibility().GetCachedName());
  // No accessible description when the accessible name matches the tooltip.
  EXPECT_TRUE(label()->GetViewAccessibility().GetCachedDescription().empty());

  // Changing the text updates the accessible name.
  const std::u16string kOtherLongText =
      u"Another string that's long enough to exceed the maximum width";
  label()->SetText(kOtherLongText);
  EXPECT_EQ(kOtherLongText, label()->GetViewAccessibility().GetCachedName());

  // Control characters aren't replaced.
  Label label_with_newline(u"Line 1\nLine 2");
  label_with_newline.GetViewAccessibility().SetName(u"Custom");
  EXPECT_EQ(u"Custom",
            label_with_newline.GetViewAccessibility().GetCachedName());
  label_with_newline.GetViewAccessibility().SetName(u"");
  EXPECT_EQ(u"Line 1\nLine 2",
            label_with_newline.GetViewAccessibility().GetCachedName());
}

// A label constructed with text and no bounds uses its text as tooltip.
TEST_P(LabelTooltipTest, TooltipOfLabelConstructedWithText) {
  Label label(u"My cool string.");
  EXPECT_EQ(label.GetText(), label.GetTooltipText());
}

TEST_P(LabelTooltipTest, TooltipPropertyAccessibility) {
  label()->SetText(u"My cool string.");
  ui::AXNodeData ax_data;

  // Initially, label has no bounds, its text does not fit, and therefore its
  // text should be returned as the tooltip text.
  // Since the tooltip text should be the same as the name, we shouldn't be
  // using it for the accessible description.
  EXPECT_EQ(label()->GetText(), label()->GetTooltipText());
  label()->GetViewAccessibility().GetAccessibleNodeData(&ax_data);
  EXPECT_FALSE(
      ax_data.HasStringAttribute(ax::mojom::StringAttribute::kDescription));
  EXPECT_EQ(label()->GetText(),
            ax_data.GetString16Attribute(ax::mojom::StringAttribute::kName));

  // When set, custom tooltip text should be returned instead of the label's
  // text. The tooltip text should be used for the accessible description.
  std::u16string tooltip_text(u"The tooltip!");
  ax_data = ui::AXNodeData();
  label()->SetCustomTooltipText(tooltip_text);
  EXPECT_EQ(tooltip_text, label()->GetTooltipText());
  label()->GetViewAccessibility().GetAccessibleNodeData(&ax_data);
  EXPECT_EQ(tooltip_text, ax_data.GetString16Attribute(
                              ax::mojom::StringAttribute::kDescription));

  // While tooltip handling is disabled, GetTooltipText() should fail.
  label()->SetHandlesTooltips(false);
  ax_data = ui::AXNodeData();
  label()->GetViewAccessibility().GetAccessibleNodeData(&ax_data);
  EXPECT_TRUE(label()->GetTooltipText().empty());
  EXPECT_FALSE(
      ax_data.HasStringAttribute(ax::mojom::StringAttribute::kDescription));
  label()->SetHandlesTooltips(true);

  // When the tooltip text is set to an empty string, the original behavior is
  // restored, and the accessible description should be cleared since the
  // accessible name would be the same as the tooltip text.
  label()->SetCustomTooltipText(std::u16string());
  ax_data = ui::AXNodeData();
  label()->GetViewAccessibility().GetAccessibleNodeData(&ax_data);
  EXPECT_EQ(label()->GetText(), label()->GetTooltipText());
  EXPECT_FALSE(
      ax_data.HasStringAttribute(ax::mojom::StringAttribute::kDescription));

  // Verify that explicitly set tooltip text is shown. It should become the
  // accessible description.
  label()->SetCustomTooltipText(tooltip_text);
  ax_data = ui::AXNodeData();
  label()->GetViewAccessibility().GetAccessibleNodeData(&ax_data);
  EXPECT_EQ(tooltip_text, label()->GetTooltipText());
  EXPECT_EQ(tooltip_text, ax_data.GetString16Attribute(
                              ax::mojom::StringAttribute::kDescription));

  // Clear out the explicitly set tooltip text. We now should not have a
  // description.
  label()->SetCustomTooltipText(std::u16string());
  ax_data = ui::AXNodeData();
  label()->GetViewAccessibility().GetAccessibleNodeData(&ax_data);
  EXPECT_FALSE(
      ax_data.HasStringAttribute(ax::mojom::StringAttribute::kDescription));

  ax_data = ui::AXNodeData();
  label()->SetCustomTooltipText(tooltip_text);

  // Make the label obscured and there is no tooltip.
  label()->SetObscured(true);
  EXPECT_TRUE(label()->GetTooltipText().empty());
  label()->GetViewAccessibility().GetAccessibleNodeData(&ax_data);
  EXPECT_FALSE(
      ax_data.HasStringAttribute(ax::mojom::StringAttribute::kDescription));

  // Unobscuring should restore the tooltip.
  label()->SetObscured(false);
  EXPECT_FALSE(label()->GetTooltipText().empty());
  ax_data = ui::AXNodeData();
  label()->GetViewAccessibility().GetAccessibleNodeData(&ax_data);
  EXPECT_EQ(tooltip_text, ax_data.GetString16Attribute(
                              ax::mojom::StringAttribute::kDescription));
}

TEST_F(LabelTest, Accessibility) {
  const std::u16string accessible_name = u"A11y text.";

  label()->SetText(u"Displayed text.");

  ui::AXNodeData node_data;
  label()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_EQ(ax::mojom::Role::kStaticText, node_data.role);
  EXPECT_EQ(label()->GetText(),
            node_data.GetString16Attribute(ax::mojom::StringAttribute::kName));
  EXPECT_FALSE(
      node_data.HasIntAttribute(ax::mojom::IntAttribute::kRestriction));

  // Setting a custom accessible name overrides the displayed text in
  // screen reader announcements.
  label()->GetViewAccessibility().SetName(accessible_name);

  node_data = ui::AXNodeData();
  label()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_EQ(accessible_name,
            node_data.GetString16Attribute(ax::mojom::StringAttribute::kName));
  EXPECT_NE(label()->GetText(),
            node_data.GetString16Attribute(ax::mojom::StringAttribute::kName));

  // Changing the displayed text will not impact the non-empty accessible name.
  label()->SetText(u"Different displayed Text.");

  node_data = ui::AXNodeData();
  label()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_EQ(accessible_name,
            node_data.GetString16Attribute(ax::mojom::StringAttribute::kName));
  EXPECT_NE(label()->GetText(),
            node_data.GetString16Attribute(ax::mojom::StringAttribute::kName));

  // Clearing the accessible name will cause the screen reader to default to
  // verbalizing the displayed text.
  label()->GetViewAccessibility().SetName(u"");

  node_data = ui::AXNodeData();
  label()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_EQ(label()->GetText(),
            node_data.GetString16Attribute(ax::mojom::StringAttribute::kName));

  // If the displayed text is the source of the accessible name, and that text
  // is cleared, the accessible name should also be cleared.
  label()->SetText(u"");
  node_data = ui::AXNodeData();
  label()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_EQ(label()->GetText(),
            node_data.GetString16Attribute(ax::mojom::StringAttribute::kName));
}

TEST_F(LabelTest, AccessibleObscured) {
  // Obscuring an empty label preserves an empty name and sets `kProtected`.
  label()->SetObscured(true);
  ExpectAccessibleState(*label(), /*is_protected=*/true, u"");
  EXPECT_EQ(ax::mojom::NameFrom::kAttributeExplicitlyEmpty,
            GetAccessibleNodeData(*label()).GetNameFrom());

  // `SetText()` while obscured updates `kName` to bullets, never plaintext.
  label()->SetText(u"secret");
  ExpectAccessibleState(*label(), /*is_protected=*/true, ObscuredText(6));

  // Unobscuring restores plaintext `kName` and clears `kProtected`.
  label()->SetObscured(false);
  ExpectAccessibleState(*label(), /*is_protected=*/false, u"secret");

  // Re-obscuring masks cached `kName` and sets `kProtected`.
  label()->SetObscured(true);
  ExpectAccessibleState(*label(), /*is_protected=*/true, ObscuredText(6));

  // Updating and clearing text while obscured updates `kName` accordingly.
  label()->SetText(u"longerpass");
  ExpectAccessibleState(*label(), /*is_protected=*/true, ObscuredText(10));

  label()->SetText(u"");
  ExpectAccessibleState(*label(), /*is_protected=*/true, u"");
  EXPECT_EQ(ax::mojom::NameFrom::kAttributeExplicitlyEmpty,
            GetAccessibleNodeData(*label()).GetNameFrom());

  // Setting non-empty text after clearing restores bullets and a non-empty
  // `NameFrom`.
  label()->SetText(u"abc");
  ExpectAccessibleState(*label(), /*is_protected=*/true, ObscuredText(3));
  EXPECT_NE(ax::mojom::NameFrom::kAttributeExplicitlyEmpty,
            GetAccessibleNodeData(*label()).GetNameFrom());

  // Constructing a label with text and then obscuring it masks `kName`.
  auto password_label = std::make_unique<Label>(u"secret");
  password_label->SetObscured(true);
  ExpectAccessibleState(*password_label, /*is_protected=*/true,
                        ObscuredText(6));
}

TEST_F(LabelTest, AccessibleObscuredCustomName) {
  static constexpr char16_t kCustomName[] = u"Password";
  label()->SetText(u"secret");
  label()->GetViewAccessibility().SetName(kCustomName);

  // Custom accessible name is preserved across `SetObscured()` and `SetText()`.
  label()->SetObscured(true);
  ExpectAccessibleState(*label(), /*is_protected=*/true, kCustomName);

  label()->SetText(u"newsecret");
  ExpectAccessibleState(*label(), /*is_protected=*/true, kCustomName);

  label()->SetObscured(false);
  ExpectAccessibleState(*label(), /*is_protected=*/false, kCustomName);

  // Clearing the custom accessible name while obscured falls back to bullets.
  label()->SetObscured(true);
  label()->GetViewAccessibility().SetName(u"");
  ExpectAccessibleState(*label(), /*is_protected=*/true, ObscuredText(9));

  // Passing `kAttributeExplicitlyEmpty` while obscured also falls back to
  // bullets rather than plaintext.
  label()->GetViewAccessibility().SetName(kCustomName);
  label()->GetViewAccessibility().SetName(
      u"", ax::mojom::NameFrom::kAttributeExplicitlyEmpty);
  ExpectAccessibleState(*label(), /*is_protected=*/true, ObscuredText(9));
}

TEST_F(LabelTest, AccessibleObscuredElided) {
  static constexpr std::u16string_view kLongSecret =
      u"a-very-long-password-that-exceeds-single-line-width";
  label()->SetMaximumWidthSingleLine(40);
  label()->SetText(kLongSecret);
  label()->SizeToPreferredSize();
  label()->SetObscured(true);

  const std::u16string display_text(label()->GetDisplayTextForTesting());
  EXPECT_FALSE(display_text.empty());
  EXPECT_LT(display_text.size(), kLongSecret.size());
  ExpectAccessibleState(*label(), /*is_protected=*/true,
                        ObscuredText(kLongSecret.size()));
  EXPECT_FALSE(GetAccessibleNodeData(*label()).HasStringAttribute(
      ax::mojom::StringAttribute::kDescription));

  // Subsequent `SetText()` still recognizes the previous un-elided default name
  // and updates to the new full bullet count.
  static constexpr std::u16string_view kOtherLongSecret =
      u"another-very-long-password-with-different-length-1234";
  label()->SetText(kOtherLongSecret);
  const std::u16string other_obscured = ObscuredText(kOtherLongSecret.size());
  ExpectAccessibleState(*label(), /*is_protected=*/true, other_obscured);

  // Clearing a custom accessible name while elided and obscured restores the
  // full un-elided bullet string.
  label()->GetViewAccessibility().SetName(u"Custom");
  label()->GetViewAccessibility().SetName(u"");
  ExpectAccessibleState(*label(), /*is_protected=*/true, other_obscured);
}

TEST_F(LabelTest, SetTextNotifiesAccessibilityEvent) {
  test::AXEventCounter counter(views::AXUpdateNotifier::Get());

  // Changing the text affects the accessible name, so it should notify.
  EXPECT_EQ(0, counter.GetCount(ax::mojom::Event::kTextChanged));
  label()->SetText(u"Example");
  EXPECT_EQ(u"Example", label()->GetViewAccessibility().GetCachedName());
  EXPECT_EQ(1, counter.GetCount(ax::mojom::Event::kTextChanged));

  // Changing the text when it doesn't affect the accessible name should not
  // notify.
  label()->GetViewAccessibility().SetName(u"Name");
  EXPECT_EQ(2, counter.GetCount(ax::mojom::Event::kTextChanged));
  label()->SetText(u"Example2");
  EXPECT_EQ(u"Name", label()->GetViewAccessibility().GetCachedName());
  EXPECT_EQ(2, counter.GetCount(ax::mojom::Event::kTextChanged));
}

TEST_F(LabelTest, SetTextFiresExactlyOneTextChangedEvent) {
  test::AXEventCounter counter(views::AXUpdateNotifier::Get());

  EXPECT_EQ(0, counter.GetCount(ax::mojom::Event::kTextChanged));

  label()->SetText(u"First");
  EXPECT_EQ(1, counter.GetCount(ax::mojom::Event::kTextChanged));

  label()->SetText(u"Second");
  EXPECT_EQ(2, counter.GetCount(ax::mojom::Event::kTextChanged));

  label()->SetText(u"Second");
  EXPECT_EQ(2, counter.GetCount(ax::mojom::Event::kTextChanged));
}

TEST_F(LabelTest, TextChangeWithoutLayout) {
  label()->SetText(u"Example");
  label()->SetBounds(0, 0, 200, 200);

  gfx::Canvas canvas(gfx::Size(200, 200), 1.0f, true);
  label()->OnPaint(&canvas);
  EXPECT_TRUE(label()->display_text_);
  EXPECT_EQ(u"Example", label()->display_text_->GetDisplayText());

  label()->SetText(u"Altered");
  // The altered text should be painted even though
  // DeprecatedLayoutImmediately() or SetBounds() are not called.
  label()->OnPaint(&canvas);
  EXPECT_TRUE(label()->display_text_);
  EXPECT_EQ(u"Altered", label()->display_text_->GetDisplayText());
}

// By default, '&' is shown as is.
TEST_F(LabelTest, MnemonicModeNoneKeepsMarkers) {
  label()->SetText(u"Se&ttings");
  EXPECT_EQ(label()->GetMnemonicMode(), Label::MnemonicMode::kNone);
  EXPECT_EQ(label()->GetText(), u"Se&ttings");
}

// kHide removes the markers without underlining the mnemonic.
TEST_F(LabelTest, MnemonicModeHideRemovesMarkers) {
  label()->SetMnemonicMode(Label::MnemonicMode::kHide);
  label()->SetText(u"Q&&&A");
  label()->SetBounds(0, 0, 200, 200);
  EXPECT_EQ(label()->GetText(), u"Q&A");
  EXPECT_EQ(label()->GetViewAccessibility().GetCachedName(), u"Q&A");

  gfx::Canvas canvas(gfx::Size(200, 200), 1.0f, true);
  label()->OnPaint(&canvas);
  ASSERT_TRUE(label()->display_text_);
  gfx::test::RenderTextTestApi render_text(label()->display_text_.get());
  const auto& underlines = render_text.styles()[gfx::TEXT_STYLE_UNDERLINE];
  EXPECT_EQ(underlines.breaks().size(), 1u);
  EXPECT_FALSE(underlines.breaks().front().second);
}

// kUnderline removes the markers and underlines only the mnemonic.
TEST_F(LabelTest, MnemonicModeUnderlineUnderlinesMnemonic) {
  label()->SetText(u"Se&ttings");
  label()->SetBounds(0, 0, 200, 200);
  label()->SetMnemonicMode(Label::MnemonicMode::kUnderline);
  EXPECT_EQ(label()->GetText(), u"Settings");

  gfx::Canvas canvas(gfx::Size(200, 200), 1.0f, true);
  label()->OnPaint(&canvas);
  ASSERT_TRUE(label()->display_text_);
  gfx::test::RenderTextTestApi render_text(label()->display_text_.get());
  const auto& underlines = render_text.styles()[gfx::TEXT_STYLE_UNDERLINE];
  EXPECT_FALSE(underlines.GetBreak(1)->second);
  EXPECT_TRUE(underlines.GetBreak(2)->second);
  EXPECT_FALSE(underlines.GetBreak(3)->second);
}

// Changing the text style rebuilds the painted text, which keeps the
// underline.
TEST_F(LabelTest, MnemonicUnderlineSurvivesTextStyleChange) {
  label()->SetMnemonicMode(Label::MnemonicMode::kUnderline);
  label()->SetText(u"Se&ttings");
  label()->SetBounds(0, 0, 200, 200);
  label()->SetTextStyle(style::STYLE_EMPHASIZED);

  gfx::Canvas canvas(gfx::Size(200, 200), 1.0f, true);
  label()->OnPaint(&canvas);
  ASSERT_TRUE(label()->display_text_);
  gfx::test::RenderTextTestApi render_text(label()->display_text_.get());
  EXPECT_TRUE(
      render_text.styles()[gfx::TEXT_STYLE_UNDERLINE].GetBreak(2)->second);
}

// Setting a text with the same displayed text but no marker removes the
// underline.
TEST_F(LabelTest, MnemonicUnderlineFollowsText) {
  label()->SetMnemonicMode(Label::MnemonicMode::kUnderline);
  label()->SetText(u"Se&ttings");
  label()->SetText(u"Settings");
  label()->SetBounds(0, 0, 200, 200);
  EXPECT_EQ(label()->GetText(), u"Settings");

  gfx::Canvas canvas(gfx::Size(200, 200), 1.0f, true);
  label()->OnPaint(&canvas);
  ASSERT_TRUE(label()->display_text_);
  gfx::test::RenderTextTestApi render_text(label()->display_text_.get());
  const auto& underlines = render_text.styles()[gfx::TEXT_STYLE_UNDERLINE];
  EXPECT_EQ(underlines.breaks().size(), 1u);
  EXPECT_FALSE(underlines.breaks().front().second);
}

TEST_F(LabelTest, AccessibleNameAndRole) {
  label()->SetText(u"Text");

  EXPECT_EQ(label()->GetViewAccessibility().GetCachedName(), u"Text");
  EXPECT_EQ(label()->GetViewAccessibility().GetCachedRole(),
            ax::mojom::Role::kStaticText);

  ui::AXNodeData data;
  label()->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetString16Attribute(ax::mojom::StringAttribute::kName),
            u"Text");
  EXPECT_EQ(data.role, ax::mojom::Role::kStaticText);

  label()->SetTextContext(style::CONTEXT_DIALOG_TITLE);

  EXPECT_EQ(label()->GetViewAccessibility().GetCachedName(), u"Text");
  EXPECT_EQ(label()->GetViewAccessibility().GetCachedRole(),
            ax::mojom::Role::kTitleBar);

  data = ui::AXNodeData();
  label()->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetString16Attribute(ax::mojom::StringAttribute::kName),
            u"Text");
  EXPECT_EQ(data.role, ax::mojom::Role::kTitleBar);

  label()->SetText(u"New Text");
  label()->GetViewAccessibility().SetRole(ax::mojom::Role::kLink);
  EXPECT_EQ(label()->GetViewAccessibility().GetCachedName(), u"New Text");
  EXPECT_EQ(label()->GetViewAccessibility().GetCachedRole(),
            ax::mojom::Role::kLink);

  data = ui::AXNodeData();
  label()->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetString16Attribute(ax::mojom::StringAttribute::kName),
            u"New Text");
  EXPECT_EQ(data.role, ax::mojom::Role::kLink);
}

TEST_F(LabelTest, EmptyLabelSizing) {
  const gfx::Size expected_size(0, label()->font_list().GetHeight());
  EXPECT_EQ(expected_size, label()->GetPreferredSize({}));
  label()->SetMultiLine(!label()->GetMultiLine());
  EXPECT_EQ(expected_size, label()->GetPreferredSize({}));
}

TEST_F(LabelTest, SingleLineSizing) {
  label()->SetText(u"A not so random string in one line.");
  const gfx::Size size = label()->GetPreferredSize({});
  EXPECT_GT(size.height(), kMinTextDimension);
  EXPECT_GT(size.width(), kMinTextDimension);

  // Setting a size smaller than preferred should not change the preferred size.
  label()->SetSize(gfx::Size(size.width() / 2, size.height() / 2));
  EXPECT_EQ(size, label()->GetPreferredSize(SizeBounds(label()->size())));

  const auto border = gfx::Insets::TLBR(10, 20, 30, 40);
  label()->SetBorder(CreateEmptyBorder(border));
  const gfx::Size size_with_border =
      label()->GetPreferredSize(SizeBounds(label()->size()));
  EXPECT_EQ(size_with_border.height(), size.height() + border.height());
  EXPECT_EQ(size_with_border.width(), size.width() + border.width());
  EXPECT_EQ(size.height() + border.height(),
            label()->GetHeightForWidth(size_with_border.width()));
}

TEST_F(LabelTest, MultilineSmallAvailableWidthSizing) {
  label()->SetMultiLine(true);
  label()->SetAllowCharacterBreak(true);
  label()->SetText(u"Too Wide.");

  // Check that Label can be laid out at a variety of small sizes,
  // splitting the words into up to one character per line if necessary.
  // Incorrect word splitting may cause infinite loops in text layout.
  gfx::Size required_size = label()->GetPreferredSize({});
  for (int i = 1; i < required_size.width(); ++i) {
    EXPECT_GT(label()->GetHeightForWidth(i), 0);
  }
}

// Verifies if SetAllowCharacterBreak(true) doesn't change the preferred size.
// See crbug.com/469559
TEST_F(LabelTest, PreferredSizeForAllowCharacterBreak) {
  label()->SetText(u"Example");
  gfx::Size preferred_size = label()->GetPreferredSize({});

  label()->SetMultiLine(true);
  label()->SetAllowCharacterBreak(true);
  EXPECT_EQ(preferred_size, label()->GetPreferredSize({}));
}

TEST_F(LabelTest, MultiLineSizing) {
  label()->SetText(u"A random string\nwith multiple lines\nand returns!");
  label()->SetMultiLine(true);

  // GetPreferredSize
  gfx::Size required_size = label()->GetPreferredSize({});
  EXPECT_GT(required_size.height(), kMinTextDimension);
  EXPECT_GT(required_size.width(), kMinTextDimension);

  // SizeToFit with unlimited width.
  label()->SizeToFit(0);
  int required_width = label()->GetLocalBounds().width();
  EXPECT_GT(required_width, kMinTextDimension);

  // SizeToFit with limited width.
  label()->SizeToFit(required_width - 1);
  int constrained_width = label()->GetLocalBounds().width();
  EXPECT_LT(constrained_width, required_width);
  EXPECT_GT(constrained_width, kMinTextDimension);

  // Change the width back to the desire width.
  label()->SizeToFit(required_width);
  EXPECT_EQ(required_width, label()->GetLocalBounds().width());

  // SizeToFit with unlimited width.
  label()->SizeToFit(0);

  // General tests for GetHeightForWidth.
  int required_height = label()->GetHeightForWidth(required_width);
  EXPECT_GT(required_height, kMinTextDimension);
  int height_for_constrained_width =
      label()->GetHeightForWidth(constrained_width);
  EXPECT_GT(height_for_constrained_width, required_height);
  // Using the constrained width or the required_width - 1 should give the
  // same result for the height because the constrainted width is the tight
  // width when given "required_width - 1" as the max width.
  EXPECT_EQ(height_for_constrained_width,
            label()->GetHeightForWidth(required_width - 1));

  // Test everything with borders.
  auto border = gfx::Insets::TLBR(10, 20, 30, 40);
  label()->SetBorder(CreateEmptyBorder(border));

  // SizeToFit and borders.
  label()->SizeToFit(0);
  int required_width_with_border = label()->GetLocalBounds().width();
  EXPECT_EQ(required_width_with_border, required_width + border.width());

  // GetHeightForWidth and borders.
  int required_height_with_border =
      label()->GetHeightForWidth(required_width_with_border);
  EXPECT_EQ(required_height_with_border, required_height + border.height());

  // Test that the border width is subtracted before doing the height
  // calculation.  If it is, then the height will grow when width
  // is shrunk.
  int height1 = label()->GetHeightForWidth(required_width_with_border - 1);
  EXPECT_GT(height1, required_height_with_border);
  EXPECT_EQ(height1, height_for_constrained_width + border.height());

  gfx::Size required_size_with_border = label()->GetPreferredSize({});
  EXPECT_EQ(required_size_with_border.height(),
            required_size.height() + border.height());
  EXPECT_EQ(required_size_with_border.width(),
            required_size.width() + border.width());
}

#if !BUILDFLAG(IS_MAC)
// TODO(warx): Remove !BUILDFLAG(IS_MAC) once SetMaxLines() is applied to MAC
// (crbug.com/758720).
TEST_F(LabelTest, MultiLineSetMaxLines) {
  // Ensure SetMaxLines clamps the line count of a string with returns.
  label()->SetText(u"first line\nsecond line\nthird line");
  label()->SetMultiLine(true);
  gfx::Size string_size = label()->GetPreferredSize({});
  label()->SetMaxLines(2);
  gfx::Size two_line_size = label()->GetPreferredSize({});
  EXPECT_EQ(string_size.width(), two_line_size.width());
  EXPECT_GT(string_size.height(), two_line_size.height());

  // Ensure GetHeightForWidth also respects SetMaxLines.
  int height = label()->GetHeightForWidth(string_size.width() / 2);
  EXPECT_EQ(height, two_line_size.height());

  // Ensure SetMaxLines also works with line wrapping for SizeToFit.
  label()->SetText(u"A long string that will be wrapped");
  label()->SetMaxLines(0);  // Used to get the uncapped height.
  label()->SizeToFit(0);    // Used to get the uncapped width.
  label()->SizeToFit(label()->GetPreferredSize({}).width() / 4);
  string_size = label()->GetPreferredSize({});
  label()->SetMaxLines(2);
  two_line_size = label()->GetPreferredSize({});
  EXPECT_EQ(string_size.width(), two_line_size.width());
  EXPECT_GT(string_size.height(), two_line_size.height());

  // Ensure SetMaxLines also works with line wrapping for SetMaximumWidth.
  label()->SetMaxLines(0);  // Used to get the uncapped height.
  label()->SizeToFit(0);    // Used to get the uncapped width.
  label()->SetMaximumWidth(label()->GetPreferredSize({}).width() / 4);
  string_size = label()->GetPreferredSize({});
  label()->SetMaxLines(2);
  two_line_size = label()->GetPreferredSize({});
  EXPECT_EQ(string_size.width(), two_line_size.width());
  EXPECT_GT(string_size.height(), two_line_size.height());

  // Ensure SetMaxLines respects the requested inset height.
  const auto border = gfx::Insets::TLBR(1, 2, 3, 4);
  label()->SetBorder(CreateEmptyBorder(border));
  EXPECT_EQ(two_line_size.height() + border.height(),
            label()->GetPreferredSize({}).height());
}
#endif

// Verifies if the combination of text eliding and multiline doesn't cause
// any side effects of size / layout calculation.
TEST_F(LabelTest, MultiLineSizingWithElide) {
  const std::u16string text =
      u"A random string\nwith multiple lines\nand returns!";
  label()->SetText(text);
  label()->SetMultiLine(true);

  gfx::Size required_size = label()->GetPreferredSize({});
  EXPECT_GT(required_size.height(), kMinTextDimension);
  EXPECT_GT(required_size.width(), kMinTextDimension);
  label()->SetBoundsRect(gfx::Rect(required_size));

  label()->SetElideBehavior(gfx::ELIDE_TAIL);
  EXPECT_EQ(required_size,
            label()->GetPreferredSize(SizeBounds(required_size)));
  EXPECT_EQ(text, label()->GetDisplayTextForTesting());

  gfx::Size narrow_size =
      label()->GetPreferredSize(SizeBounds(required_size.width() - 1, {}));
  EXPECT_GT(required_size.width(), narrow_size.width());
  EXPECT_LT(required_size.height(), narrow_size.height());

  // SetBounds() doesn't change the preferred size.
  label()->SetBounds(0, 0, narrow_size.width() - 1, narrow_size.height());
  EXPECT_EQ(narrow_size, label()->GetPreferredSize(
                             SizeBounds(required_size.width() - 1, {})));

  // Paint() doesn't change the preferred size.
  gfx::Canvas canvas;
  label()->OnPaint(&canvas);
  EXPECT_EQ(narrow_size, label()->GetPreferredSize(
                             SizeBounds(required_size.width() - 1, {})));
}

// Check that labels support GetTooltipHandlerForPoint.
TEST_P(LabelTooltipTest, GetTooltipHandlerForPoint) {
  label()->SetText(u"A string that's long enough to exceed the bounds");
  label()->SetBounds(0, 0, 10, 10);

  // By default, labels start out as tooltip handlers.
  ASSERT_TRUE(label()->GetHandlesTooltips());

  // There's a default tooltip if the text is too big to fit.
  EXPECT_EQ(label(), label()->GetTooltipHandlerForPoint(gfx::Point(2, 2)));

  // If tooltip handling is disabled, the label should not provide a tooltip
  // handler.
  label()->SetHandlesTooltips(false);
  EXPECT_FALSE(label()->GetTooltipHandlerForPoint(gfx::Point(2, 2)));
  label()->SetHandlesTooltips(true);

  // If there's no default tooltip, this should return NULL.
  label()->SetBounds(0, 0, 500, 50);
  EXPECT_FALSE(label()->GetTooltipHandlerForPoint(gfx::Point(2, 2)));

  label()->SetCustomTooltipText(u"a tooltip");
  // If the point hits the label, and tooltip is set, the label should be
  // returned as its tooltip handler.
  EXPECT_EQ(label(), label()->GetTooltipHandlerForPoint(gfx::Point(2, 2)));

  // Additionally, GetTooltipHandlerForPoint should verify that the label
  // actually contains the point.
  EXPECT_FALSE(label()->GetTooltipHandlerForPoint(gfx::Point(2, 51)));
  EXPECT_FALSE(label()->GetTooltipHandlerForPoint(gfx::Point(-1, 20)));

  // Again, if tooltip handling is disabled, the label should not provide a
  // tooltip handler.
  label()->SetHandlesTooltips(false);
  EXPECT_FALSE(label()->GetTooltipHandlerForPoint(gfx::Point(2, 2)));
  EXPECT_FALSE(label()->GetTooltipHandlerForPoint(gfx::Point(2, 51)));
  EXPECT_FALSE(label()->GetTooltipHandlerForPoint(gfx::Point(-1, 20)));
  label()->SetHandlesTooltips(true);

  // GetTooltipHandlerForPoint works should work in child bounds.
  label()->SetBounds(2, 2, 10, 10);
  EXPECT_EQ(label(), label()->GetTooltipHandlerForPoint(gfx::Point(1, 5)));
  EXPECT_FALSE(label()->GetTooltipHandlerForPoint(gfx::Point(3, 11)));
}

// Check that label releases its internal layout data when it's unnecessary.
TEST_F(LabelTest, ResetRenderTextData) {
  label()->SetText(u"Example");
  label()->SizeToPreferredSize();
  gfx::Size preferred_size = label()->GetPreferredSize({});

  EXPECT_NE(gfx::Size(), preferred_size);
  EXPECT_FALSE(label()->display_text_);

  gfx::Canvas canvas(preferred_size, 1.0f, true);
  label()->OnPaint(&canvas);
  EXPECT_TRUE(label()->display_text_);

  // Label should recreate its RenderText object when it's invisible, to release
  // the layout structures and data.
  label()->SetVisible(false);
  EXPECT_FALSE(label()->display_text_);

  // Querying fields or size information should not recompute the layout
  // unnecessarily.
  EXPECT_EQ(u"Example", label()->GetText());
  EXPECT_FALSE(label()->display_text_);

  EXPECT_EQ(preferred_size, label()->GetPreferredSize({}));
  EXPECT_FALSE(label()->display_text_);

  // RenderText data should be back when it's necessary.
  label()->SetVisible(true);
  EXPECT_FALSE(label()->display_text_);

  label()->OnPaint(&canvas);
  EXPECT_TRUE(label()->display_text_);

  // Changing to non-empty bounds updates |display_text_|'s display rect in
  // place to preserve shaped runs.
  label()->SetBounds(0, 0, 10, 10);
  ASSERT_TRUE(label()->display_text_);
  EXPECT_EQ(gfx::Rect(0, 0, 10, 10), label()->display_text_->display_rect());

  // Changing to empty bounds resets |display_text_|. It'll recover next time
  // it's drawn with non-empty bounds.
  label()->SetBounds(0, 0, 0, 0);
  EXPECT_FALSE(label()->display_text_);

  label()->SetBounds(0, 0, 10, 10);
  label()->OnPaint(&canvas);
  EXPECT_TRUE(label()->display_text_);
}

TEST_F(LabelTest, MultilineSupportedRenderText) {
  label()->SetText(u"Example of\nmultilined label");
  label()->SetMultiLine(true);
  label()->SizeToPreferredSize();

  gfx::Canvas canvas(label()->GetPreferredSize({}), 1.0f, true);
  label()->OnPaint(&canvas);

  // There's only RenderText instance, which should have multiple lines.
  ASSERT_TRUE(label()->display_text_);
  EXPECT_EQ(2u, label()->display_text_->GetNumLines());
}

// Ensures SchedulePaint() calls are not made in OnPaint().
TEST_F(LabelTest, NoSchedulePaintInOnPaint) {
  TestLabel label;
  int count = 0;
  const auto expect_paint_count_increased = [&]() {
    EXPECT_GT(label.schedule_paint_count(), count);
    count = label.schedule_paint_count();
  };

  // Initialization should schedule at least one paint, but the precise number
  // doesn't really matter.
  expect_paint_count_increased();

  // Painting should never schedule another paint.
  label.SimulatePaint();
  EXPECT_EQ(count, label.schedule_paint_count());

  // Test a few things that should schedule paints. Multiple times is OK.
  label.SetEnabled(false);
  expect_paint_count_increased();

  label.SetText(base::StrCat({label.GetText(), u"Changed"}));
  expect_paint_count_increased();

  label.SizeToPreferredSize();
  expect_paint_count_increased();

  label.SetEnabledColor(SK_ColorBLUE);
  expect_paint_count_increased();

  label.SimulatePaint();
  EXPECT_EQ(count, label.schedule_paint_count());  // Unchanged.
}

TEST_F(LabelTest, EmptyLabel) {
  label()->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  label()->RequestFocus();
  label()->SizeToPreferredSize();
  EXPECT_TRUE(label()->size().IsEmpty());

  // With no text, neither links nor labels have a size in any dimension.
  Link concrete_link;
  EXPECT_TRUE(concrete_link.GetPreferredSize({}).IsEmpty());
}

TEST_F(LabelTest, CanForceDirectionality) {
  Label bidi_text_force_url(ToRTL("0123456") + u".com", 0, style::STYLE_PRIMARY,
                            gfx::DirectionalityMode::DIRECTIONALITY_AS_URL);
  EXPECT_EQ(base::i18n::TextDirection::LEFT_TO_RIGHT,
            bidi_text_force_url.GetTextDirectionForTesting());

  Label rtl_text_force_ltr(ToRTL("0123456"), 0, style::STYLE_PRIMARY,
                           gfx::DirectionalityMode::DIRECTIONALITY_FORCE_LTR);
  EXPECT_EQ(base::i18n::TextDirection::LEFT_TO_RIGHT,
            rtl_text_force_ltr.GetTextDirectionForTesting());

  Label ltr_text_force_rtl(u"0123456", 0, style::STYLE_PRIMARY,
                           gfx::DirectionalityMode::DIRECTIONALITY_FORCE_RTL);
  EXPECT_EQ(base::i18n::TextDirection::RIGHT_TO_LEFT,
            ltr_text_force_rtl.GetTextDirectionForTesting());
}

TEST_F(LabelTest, SetDirectionalityMode) {
  Label label(ToRTL("0123456"));
  EXPECT_EQ(base::i18n::TextDirection::RIGHT_TO_LEFT,
            label.GetTextDirectionForTesting());

  label.SetDirectionalityMode(
      gfx::DirectionalityMode::DIRECTIONALITY_FORCE_LTR);
  EXPECT_EQ(base::i18n::TextDirection::LEFT_TO_RIGHT,
            label.GetTextDirectionForTesting());

  label.SetDirectionalityMode(
      gfx::DirectionalityMode::DIRECTIONALITY_FORCE_RTL);
  EXPECT_EQ(base::i18n::TextDirection::RIGHT_TO_LEFT,
            label.GetTextDirectionForTesting());

  label.SetDirectionalityMode(gfx::DirectionalityMode::DIRECTIONALITY_AS_URL);
  EXPECT_EQ(base::i18n::TextDirection::LEFT_TO_RIGHT,
            label.GetTextDirectionForTesting());
}

TEST_F(LabelTest, DefaultDirectionalityIsFromText) {
  Label ltr(u"Foo");
  EXPECT_EQ(base::i18n::TextDirection::LEFT_TO_RIGHT,
            ltr.GetTextDirectionForTesting());

  Label rtl(ToRTL("0123456"));
  EXPECT_EQ(base::i18n::TextDirection::RIGHT_TO_LEFT,
            rtl.GetTextDirectionForTesting());
}

TEST_F(LabelTest, IsDisplayTextTruncated) {
  const std::u16string text = u"A random string";
  label()->SetText(text);

  gfx::Size zero_size;
  label()->SetElideBehavior(gfx::ELIDE_TAIL);
  label()->SetBoundsRect(gfx::Rect(zero_size));
  EXPECT_TRUE(label()->IsDisplayTextTruncated());

  label()->SetElideBehavior(gfx::NO_ELIDE);
  EXPECT_TRUE(label()->IsDisplayTextTruncated());

  gfx::Size minimum_size(1, 1);
  label()->SetBoundsRect(gfx::Rect(minimum_size));
  EXPECT_TRUE(label()->IsDisplayTextTruncated());

  gfx::Size enough_size(100, 100);
  label()->SetBoundsRect(gfx::Rect(enough_size));
  EXPECT_FALSE(label()->IsDisplayTextTruncated());

  const std::u16string empty_text;
  label()->SetText(empty_text);
  EXPECT_FALSE(label()->IsDisplayTextTruncated());
  label()->SetBoundsRect(gfx::Rect(zero_size));
  EXPECT_FALSE(label()->IsDisplayTextTruncated());
}

TEST_F(LabelTest, TextChangedCallback) {
  bool text_changed = false;
  auto subscription = label()->AddTextChangedCallback(base::BindRepeating(
      [](bool* text_changed) { *text_changed = true; }, &text_changed));

  label()->SetText(u"abc");
  EXPECT_TRUE(text_changed);
}

// Verify that GetSubstringBounds returns the correct bounds, accounting for
// label insets.
TEST_F(LabelTest, GetSubstringBounds) {
  label()->SetText(u"abc");
  auto substring_bounds = label()->GetSubstringBounds(gfx::Range(0, 3));
  EXPECT_EQ(1u, substring_bounds.size());

  auto insets = gfx::Insets::TLBR(2, 3, 4, 5);
  label()->SetBorder(CreateEmptyBorder(insets));
  auto substring_bounds_with_inset =
      label()->GetSubstringBounds(gfx::Range(0, 3));
  EXPECT_EQ(1u, substring_bounds_with_inset.size());
  EXPECT_EQ(substring_bounds[0].x() + 3, substring_bounds_with_inset[0].x());
  EXPECT_EQ(substring_bounds[0].y() + 2, substring_bounds_with_inset[0].y());
  EXPECT_EQ(substring_bounds[0].width(),
            substring_bounds_with_inset[0].width());
  EXPECT_EQ(substring_bounds[0].height(),
            substring_bounds_with_inset[0].height());
}

// TODO(crbug.com/40725997): Enable on ChromeOS along with the DCHECK in Label.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_ChecksSubpixelRenderingOntoOpaqueSurface \
  DISABLED_ChecksSubpixelRenderingOntoOpaqueSurface
#else
#define MAYBE_ChecksSubpixelRenderingOntoOpaqueSurface \
  ChecksSubpixelRenderingOntoOpaqueSurface
#endif
// Ensures DCHECK for subpixel rendering on transparent layer is working.
TEST_F(LabelTest, MAYBE_ChecksSubpixelRenderingOntoOpaqueSurface) {
  View* view =
      widget()->GetContentsView()->AddChildView(std::make_unique<View>());
  Label* label = view->AddChildView(std::make_unique<TestLabel>());
  EXPECT_TRUE(label->GetSubpixelRenderingEnabled());

  gfx::Canvas canvas;

  // Painting on a view not painted to a layer should be fine.
  label->OnPaint(&canvas);

  // Painting to an opaque layer should also be fine.
  view->SetPaintToLayer();
  label->OnPaint(&canvas);

  // Set up a transparent layer for the parent view.
  view->layer()->SetFillsBoundsOpaquely(false);

  // Painting on a transparent layer should DCHECK.
  // TODO(crbug.com/40725997): The EXPECT_CHECK_DEATH needs
  // !BUILDFLAG(IS_CHROMEOS).
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_DCHECK_DEATH(label->OnPaint(&canvas));
#endif

  // We should not DCHECK if the check is skipped.
  label->SetSkipSubpixelRenderingOpacityCheck(true);
  label->OnPaint(&canvas);
  label->SetSkipSubpixelRenderingOpacityCheck(false);

  // Painting onto a transparent layer should not DCHECK if there's an opaque
  // background in a parent of the Label.
  view->SetBackground(CreateSolidBackground(SK_ColorWHITE));
  label->OnPaint(&canvas);
}

#if BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)
TEST_F(LabelTest, WordOffsets) {
  const ::ui::ScopedAXModeSetter ax_mode_setter(ui::AXMode::kNativeAPIs);
  MockAXModeAdded();
  ASSERT_TRUE(label()->GetViewAccessibility().is_initialized());
  const std::u16string text = u"This is a string";
  label()->SetText(text);
  label()->SizeToPreferredSize();
  EXPECT_EQ(text, label()->GetDisplayTextForTesting());
  ui::AXNodeData node_data;
  label()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  std::vector<int32_t> expected_starts = {0, 5, 8, 10};
  std::vector<int32_t> expected_ends = {4, 7, 9, 16};
  EXPECT_EQ(
      node_data.GetIntListAttribute(ax::mojom::IntListAttribute::kWordStarts),
      expected_starts);
  EXPECT_EQ(
      node_data.GetIntListAttribute(ax::mojom::IntListAttribute::kWordEnds),
      expected_ends);
}

TEST_F(LabelTest, WordOffsetsAXNotOn) {
  const ::ui::ScopedAXModeSetter ax_mode_setter(ui::AXMode::kNativeAPIs);
  ASSERT_FALSE(label()->GetViewAccessibility().is_initialized());
  const std::u16string text = u"This is a string";
  label()->SetText(text);
  label()->SizeToPreferredSize();
  EXPECT_EQ(text, label()->GetDisplayTextForTesting());
  ui::AXNodeData node_data;
  label()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  std::vector<int32_t> expected_starts = {};
  std::vector<int32_t> expected_ends = {};
  EXPECT_EQ(
      node_data.GetIntListAttribute(ax::mojom::IntListAttribute::kWordStarts),
      expected_starts);
  EXPECT_EQ(
      node_data.GetIntListAttribute(ax::mojom::IntListAttribute::kWordEnds),
      expected_ends);
}

TEST_F(LabelTest, AccessibleGraphemeOffsets) {
  const ::ui::ScopedAXModeSetter ax_mode_setter(ui::AXMode::kNativeAPIs);
  MockAXModeAdded();
  ASSERT_TRUE(label()->GetViewAccessibility().is_initialized());
  struct Case {
    std::u16string text;
    std::vector<int32_t> expected_offsets;
  };
  const auto cases = std::to_array<Case>({
      {std::u16string(), {}},
      // LTR.
      {u"This is a string",
       {0, 6, 13, 15, 21, 24, 27, 32, 35, 41, 45, 50, 54, 58, 61, 68, 76}},
      // RTL: should render left-to-right as "<space>43210 \n cba9876".
      // Note this used to say "Arabic language", in Arabic, but the last
      // character in the string (\u0629) got fancy in an updated Mac font, so
      // now the penultimate character repeats.
      //
      // TODO(accessibility): This is not the correct order of grapheme offsets.
      // Blink returns the offsets from the right boundary when in RTL and so
      // should we for Views.
      {u"اللغة العربيي",
       {67, 63, 59, 52, 46, 43, 40, 36, 29, 24, 20, 16, 6, 17}},
      // LTR कि (DEVANAGARI KA with VOWEL I) (2-char grapheme), LTR abc, and LTR
      // कि.
      {u"\u0915\u093fabc\u0915\u093f", {10, 23, 29, 36, 42, 56}},
      // LTR ab, LTR कि (DEVANAGARI KA with VOWEL I) (2-char grapheme), LTR cd.
      {u"ab\u0915\u093fcd", {3, 9, 16, 29, 35, 43}},
      // LTR ab, 𝄞 'MUSICAL SYMBOL G CLEF' U+1D11E (surrogate pair), LTR cd.
      // Windows requires wide strings for \Unnnnnnnn universal character names.
      {u"ab\U0001D11Ecd", {4, 10, 17, 23, 29, 37}},
  });

  for (size_t i = 0; i < std::size(cases); i++) {
    ASSERT_TRUE(label()->GetViewAccessibility().is_initialized());
    SCOPED_TRACE(base::StringPrintf("Testing cases[%" PRIuS "]", i));
    label()->SetText(cases[i].text);
    label()->SizeToPreferredSize();
    EXPECT_EQ(cases[i].text, label()->GetDisplayTextForTesting());

    ui::AXNodeData node_data;
    label()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
    EXPECT_EQ(node_data.GetIntListAttribute(
                  ax::mojom::IntListAttribute::kCharacterOffsets),
              cases[i].expected_offsets);
  }
}

TEST_F(LabelTest, AccessibleGraphemeOffsetsObscured) {
  const ::ui::ScopedAXModeSetter ax_mode_setter(ui::AXMode::kNativeAPIs);
  MockAXModeAdded();
  ASSERT_TRUE(label()->GetViewAccessibility().is_initialized());
  const std::u16string text = u"password";
  label()->SetText(text);
  label()->SizeToPreferredSize();
  label()->SetObscured(true);
  EXPECT_EQ(
      std::u16string(text.size(), gfx::RenderText::kPasswordReplacementChar),
      label()->GetDisplayTextForTesting());
  ui::AXNodeData node_data;
  label()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  std::vector<int32_t> expected_offsets = {6, 10, 15, 20, 25, 30, 35, 40, 45};
  EXPECT_EQ(node_data.GetIntListAttribute(
                ax::mojom::IntListAttribute::kCharacterOffsets),
            expected_offsets);
}

TEST_F(LabelTest, WordOffsetsObscured) {
  const ::ui::ScopedAXModeSetter ax_mode_setter(ui::AXMode::kNativeAPIs);
  MockAXModeAdded();
  ASSERT_TRUE(label()->GetViewAccessibility().is_initialized());
  label()->SetText(u"two words");
  label()->SizeToPreferredSize();
  const ui::AXNodeData initial_data = GetAccessibleNodeData(*label());
  const std::vector<int32_t> initial_starts = {0, 4};
  const std::vector<int32_t> initial_ends = {3, 9};
  EXPECT_EQ(initial_data.GetIntListAttribute(
                ax::mojom::IntListAttribute::kWordStarts),
            initial_starts);
  EXPECT_EQ(
      initial_data.GetIntListAttribute(ax::mojom::IntListAttribute::kWordEnds),
      initial_ends);

  label()->SetObscured(true);
  ExpectObscuredWordOffsetsEmpty(*label());

  // Updating to another multi-word string while obscured keeps word boundaries
  // empty.
  label()->SetText(u"three more words");
  label()->SizeToPreferredSize();
  ExpectObscuredWordOffsetsEmpty(*label());

  label()->SetObscured(false);
  const ui::AXNodeData node_data = GetAccessibleNodeData(*label());
  const std::vector<int32_t> expected_starts = {0, 6, 11};
  const std::vector<int32_t> expected_ends = {5, 10, 16};
  EXPECT_EQ(
      node_data.GetIntListAttribute(ax::mojom::IntListAttribute::kWordStarts),
      expected_starts);
  EXPECT_EQ(
      node_data.GetIntListAttribute(ax::mojom::IntListAttribute::kWordEnds),
      expected_ends);
}

TEST_F(LabelTest, WordOffsetsObscuredOnInit) {
  const ::ui::ScopedAXModeSetter ax_mode_setter(ui::AXMode::kNativeAPIs);
  ASSERT_FALSE(label()->GetViewAccessibility().is_initialized());
  label()->SetText(u"two words");
  label()->SetObscured(true);
  label()->SizeToPreferredSize();
  // Build `display_text_` so `OnAccessibilityInitializing()` computes offsets.
  EXPECT_EQ(ObscuredText(9), label()->GetDisplayTextForTesting());

  MockAXModeAdded();
  ASSERT_TRUE(label()->GetViewAccessibility().is_initialized());
  ExpectObscuredWordOffsetsEmpty(*label());
}

TEST_F(LabelTest, AccessibleGraphemeOffsetsElided) {
  const ::ui::ScopedAXModeSetter ax_mode_setter(ui::AXMode::kNativeAPIs);
  MockAXModeAdded();
  ASSERT_TRUE(label()->GetViewAccessibility().is_initialized());
  label()->SetElideBehavior(gfx::NO_ELIDE);
  const std::u16string text = u"This is a string";

  label()->SetText(text);
  gfx::Size size = label()->GetPreferredSize({});
  label()->SetBoundsRect(gfx::Rect(size));
  EXPECT_EQ(text, label()->GetDisplayTextForTesting());

  size.set_width(size.width() / 2);
  label()->SetBoundsRect(gfx::Rect(size));

  label()->SetElideBehavior(gfx::ELIDE_TAIL);
  EXPECT_GT(text.size(), label()->GetDisplayTextForTesting().size());
  EXPECT_EQ(u"This i\x2026", label()->GetDisplayTextForTesting());

  ui::AXNodeData node_data;
  label()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  std::vector<int32_t> expected_offsets = {1,  7,  14, 16, 22, 25, 28, 38, 38,
                                           38, 38, 38, 38, 38, 38, 38, 38};
  EXPECT_EQ(node_data.GetIntListAttribute(
                ax::mojom::IntListAttribute::kCharacterOffsets),
            expected_offsets);
}
#endif  // BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)

TEST_F(LabelSelectionTest, Selectable) {
  // By default, labels don't support text selection.
  EXPECT_FALSE(label()->GetSelectable());

  ASSERT_TRUE(label()->SetSelectable(true));
  EXPECT_TRUE(label()->GetSelectable());

  // Verify that making a label multiline still causes the label to support text
  // selection.
  label()->SetMultiLine(true);
  EXPECT_TRUE(label()->GetSelectable());

  // Verify that obscuring the label text causes the label to not support text
  // selection.
  label()->SetObscured(true);
  EXPECT_FALSE(label()->GetSelectable());
}

// Verify that labels supporting text selection get focus on clicks.
TEST_F(LabelSelectionTest, FocusOnClick) {
  label()->SetText(u"text");
  label()->SizeToPreferredSize();

  // By default, labels don't get focus on click.
  PerformClick(gfx::Point());
  EXPECT_NE(label(), GetFocusedView());

  ASSERT_TRUE(label()->SetSelectable(true));
  PerformClick(gfx::Point());
  EXPECT_EQ(label(), GetFocusedView());
}

// Verify that labels supporting text selection do not get focus on tab
// traversal by default.
TEST_F(LabelSelectionTest, FocusTraversal) {
  // Add another view before |label()|.
  View* view = new View();
  view->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  widget()->GetContentsView()->AddChildViewAt(view, 0);

  // By default, labels are not focusable.
  view->RequestFocus();
  EXPECT_EQ(view, GetFocusedView());
  widget()->GetFocusManager()->AdvanceFocus(false);
  EXPECT_NE(label(), GetFocusedView());

  // On enabling text selection, labels can get focus on clicks but not via tab
  // traversal.
  view->RequestFocus();
  EXPECT_EQ(view, GetFocusedView());
  EXPECT_TRUE(label()->SetSelectable(true));
  widget()->GetFocusManager()->AdvanceFocus(false);
  EXPECT_NE(label(), GetFocusedView());

  // A label with FocusBehavior::ALWAYS should get focus via tab traversal.
  view->RequestFocus();
  EXPECT_EQ(view, GetFocusedView());
  EXPECT_TRUE(label()->SetSelectable(false));
  label()->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  widget()->GetFocusManager()->AdvanceFocus(false);
  EXPECT_EQ(label(), GetFocusedView());
}

// Verify label text selection behavior on double and triple clicks.
TEST_F(LabelSelectionTest, DoubleTripleClick) {
  label()->SetText(u"Label double click");
  label()->SizeToPreferredSize();
  ASSERT_TRUE(label()->SetSelectable(true));

  PerformClick(GetCursorPoint(0));
  EXPECT_TRUE(GetSelectedText().empty());

  // Double clicking should select the word under cursor.
  PerformClick(GetCursorPoint(0));
  EXPECT_EQ(u"Label", GetSelectedText());

  // Triple clicking should select all the text.
  PerformClick(GetCursorPoint(0));
  EXPECT_EQ(label()->GetText(), GetSelectedText());

  // Clicking again should alternate to double click.
  PerformClick(GetCursorPoint(0));
  EXPECT_EQ(u"Label", GetSelectedText());

  // Clicking at another location should clear the selection.
  PerformClick(GetCursorPoint(8));
  EXPECT_TRUE(GetSelectedText().empty());
  PerformClick(GetCursorPoint(8));
  EXPECT_EQ(u"double", GetSelectedText());
}

// Verify label text selection behavior on mouse drag.
TEST_F(LabelSelectionTest, MouseDrag) {
  label()->SetText(u"Label mouse drag");
  label()->SizeToPreferredSize();
  ASSERT_TRUE(label()->SetSelectable(true));

  PerformMousePress(GetCursorPoint(5));
  PerformMouseDragTo(GetCursorPoint(0));
  EXPECT_EQ(u"Label", GetSelectedText());

  PerformMouseDragTo(GetCursorPoint(8));
  EXPECT_EQ(u" mo", GetSelectedText());

  PerformMouseDragTo(gfx::Point(200, GetCursorPoint(0).y()));
  PerformMouseRelease(gfx::Point(200, GetCursorPoint(0).y()));
  EXPECT_EQ(u" mouse drag", GetSelectedText());

  event_generator()->PressKey(ui::VKEY_C, kControlCommandModifier);
  EXPECT_EQ(u" mouse drag", GetClipboardText(ui::ClipboardBuffer::kCopyPaste));
}

TEST_F(LabelSelectionTest, MouseDragMultilineLTR) {
  label()->SetMultiLine(true);
  label()->SetText(u"abcd\nefgh");
  label()->SizeToPreferredSize();
  ASSERT_TRUE(label()->SetSelectable(true));
  ASSERT_EQ(2u, GetLineCount());

  PerformMousePress(GetCursorPoint(2));
  PerformMouseDragTo(GetCursorPoint(0));
  EXPECT_EQ(u"ab", GetSelectedText());

  PerformMouseDragTo(GetCursorPoint(7));
  EXPECT_EQ(u"cd\nef", GetSelectedText());

  PerformMouseDragTo(gfx::Point(-5, GetCursorPoint(6).y()));
  EXPECT_EQ(u"cd\n", GetSelectedText());

  PerformMouseDragTo(gfx::Point(100, GetCursorPoint(6).y()));
  EXPECT_EQ(u"cd\nefgh", GetSelectedText());

  const auto points = std::to_array<gfx::Point>({
      {GetCursorPoint(1).x(), -5},   // NW.
      {GetCursorPoint(2).x(), -5},   // NORTH.
      {GetCursorPoint(3).x(), -5},   // NE.
      {GetCursorPoint(8).x(), 100},  // SE.
      {GetCursorPoint(7).x(), 100},  // SOUTH.
      {GetCursorPoint(6).x(), 100},  // SW.
  });
  constexpr const char16_t* kExtendLeft = u"ab";
  constexpr const char16_t* kExtendRight = u"cd\nefgh";

  // For multiline, N* extends left, S* extends right.
  PerformMouseDragTo(points[NW]);
  EXPECT_EQ(kExtends ? kExtendLeft : u"b", GetSelectedText());
  PerformMouseDragTo(points[NORTH]);
  EXPECT_EQ(kExtends ? kExtendLeft : u"", GetSelectedText());
  PerformMouseDragTo(points[NE]);
  EXPECT_EQ(kExtends ? kExtendLeft : u"c", GetSelectedText());
  PerformMouseDragTo(points[SE]);
  EXPECT_EQ(kExtends ? kExtendRight : u"cd\nefg", GetSelectedText());
  PerformMouseDragTo(points[SOUTH]);
  EXPECT_EQ(kExtends ? kExtendRight : u"cd\nef", GetSelectedText());
  PerformMouseDragTo(points[SW]);
  EXPECT_EQ(kExtends ? kExtendRight : u"cd\ne", GetSelectedText());
}

// Single line fields consider the x offset as well. Ties go to the right.
TEST_F(LabelSelectionTest, MouseDragSingleLineLTR) {
  label()->SetText(u"abcdef");
  label()->SizeToPreferredSize();
  ASSERT_TRUE(label()->SetSelectable(true));
  PerformMousePress(GetCursorPoint(2));
  const auto points = std::to_array<gfx::Point>({
      {GetCursorPoint(1).x(), -5},   // NW.
      {GetCursorPoint(2).x(), -5},   // NORTH.
      {GetCursorPoint(3).x(), -5},   // NE.
      {GetCursorPoint(3).x(), 100},  // SE.
      {GetCursorPoint(2).x(), 100},  // SOUTH.
      {GetCursorPoint(1).x(), 100},  // SW.
  });
  constexpr const char16_t* kExtendLeft = u"ab";
  constexpr const char16_t* kExtendRight = u"cdef";

  // For single line, western directions extend left, all others extend right.
  PerformMouseDragTo(points[NW]);
  EXPECT_EQ(kExtends ? kExtendLeft : u"b", GetSelectedText());
  PerformMouseDragTo(points[NORTH]);
  EXPECT_EQ(kExtends ? kExtendRight : u"", GetSelectedText());
  PerformMouseDragTo(points[NE]);
  EXPECT_EQ(kExtends ? kExtendRight : u"c", GetSelectedText());
  PerformMouseDragTo(points[SE]);
  EXPECT_EQ(kExtends ? kExtendRight : u"c", GetSelectedText());
  PerformMouseDragTo(points[SOUTH]);
  EXPECT_EQ(kExtends ? kExtendRight : u"", GetSelectedText());
  PerformMouseDragTo(points[SW]);
  EXPECT_EQ(kExtends ? kExtendLeft : u"b", GetSelectedText());
}

TEST_F(LabelSelectionTest, MouseDragMultilineRTL) {
  label()->SetMultiLine(true);
  label()->SetText(ToRTL("012\n345"));
  // Sanity check.
  EXPECT_EQ(u"\x5d0\x5d1\x5d2\n\x5d3\x5d4\x5d5", label()->GetText());

  label()->SizeToPreferredSize();
  ASSERT_TRUE(label()->SetSelectable(true));
  ASSERT_EQ(2u, GetLineCount());

  PerformMousePress(GetCursorPoint(1));  // Note: RTL drag starts at 1, not 2.
  PerformMouseDragTo(GetCursorPoint(0));
  EXPECT_EQ(ToRTL("0"), GetSelectedText());

  PerformMouseDragTo(GetCursorPoint(6));
  EXPECT_EQ(ToRTL("12\n34"), GetSelectedText());

  PerformMouseDragTo(gfx::Point(-5, GetCursorPoint(6).y()));
  EXPECT_EQ(ToRTL("12\n345"), GetSelectedText());

  PerformMouseDragTo(gfx::Point(100, GetCursorPoint(6).y()));
  EXPECT_EQ(ToRTL("12\n"), GetSelectedText());

  const auto points = std::to_array<gfx::Point>({
      {GetCursorPoint(2).x(), -5},   // NW: Now towards the end of the string.
      {GetCursorPoint(1).x(), -5},   // NORTH,
      {GetCursorPoint(0).x(), -5},   // NE: Towards the start.
      {GetCursorPoint(4).x(), 100},  // SE.
      {GetCursorPoint(5).x(), 100},  // SOUTH.
      {GetCursorPoint(6).x(), 100},  // SW.
  });

  // Visual right, so to the beginning of the string for RTL.
  const std::u16string extend_right = ToRTL("0");
  const std::u16string extend_left = ToRTL("12\n345");

  // For multiline, N* extends right, S* extends left.
  PerformMouseDragTo(points[NW]);
  EXPECT_EQ(kExtends ? extend_right : ToRTL("1"), GetSelectedText());
  PerformMouseDragTo(points[NORTH]);
  EXPECT_EQ(kExtends ? extend_right : ToRTL(""), GetSelectedText());
  PerformMouseDragTo(points[NE]);
  EXPECT_EQ(kExtends ? extend_right : ToRTL("0"), GetSelectedText());
  PerformMouseDragTo(points[SE]);
  EXPECT_EQ(kExtends ? extend_left : ToRTL("12\n"), GetSelectedText());
  PerformMouseDragTo(points[SOUTH]);
  EXPECT_EQ(kExtends ? extend_left : ToRTL("12\n3"), GetSelectedText());
  PerformMouseDragTo(points[SW]);
  EXPECT_EQ(kExtends ? extend_left : ToRTL("12\n34"), GetSelectedText());
}

TEST_F(LabelSelectionTest, MouseDragSingleLineRTL) {
  label()->SetText(ToRTL("0123456"));
  label()->SizeToPreferredSize();
  ASSERT_TRUE(label()->SetSelectable(true));

  PerformMousePress(GetCursorPoint(1));
  const std::vector<gfx::Point> points{
      {GetCursorPoint(2).x(), -5},   // NW.
      {GetCursorPoint(1).x(), -5},   // NORTH.
      {GetCursorPoint(0).x(), -5},   // NE.
      {GetCursorPoint(0).x(), 100},  // SE.
      {GetCursorPoint(1).x(), 100},  // SOUTH.
      {GetCursorPoint(2).x(), 100},  // SW.
  };

  // Visual right, so to the beginning of the string for RTL.
  const std::u16string extend_right = ToRTL("0");
  const std::u16string extend_left = ToRTL("123456");

  // For single line, western directions extend left, all others extend right.
  PerformMouseDragTo(points[NW]);
  EXPECT_EQ(kExtends ? extend_left : ToRTL("1"), GetSelectedText());
  PerformMouseDragTo(points[NORTH]);
  EXPECT_EQ(kExtends ? extend_right : ToRTL(""), GetSelectedText());
  PerformMouseDragTo(points[NE]);
  EXPECT_EQ(kExtends ? extend_right : ToRTL("0"), GetSelectedText());
  PerformMouseDragTo(points[SE]);
  EXPECT_EQ(kExtends ? extend_right : ToRTL("0"), GetSelectedText());
  PerformMouseDragTo(points[SOUTH]);
  EXPECT_EQ(kExtends ? extend_right : ToRTL(""), GetSelectedText());
  PerformMouseDragTo(points[SW]);
  EXPECT_EQ(kExtends ? extend_left : ToRTL("1"), GetSelectedText());
}

// Verify the initially selected word on a double click, remains selected on
// mouse dragging.
TEST_F(LabelSelectionTest, MouseDragWord) {
  label()->SetText(u"Label drag word");
  label()->SizeToPreferredSize();
  ASSERT_TRUE(label()->SetSelectable(true));

  PerformClick(GetCursorPoint(8));
  PerformMousePress(GetCursorPoint(8));
  EXPECT_EQ(u"drag", GetSelectedText());

  PerformMouseDragTo(GetCursorPoint(0));
  EXPECT_EQ(u"Label drag", GetSelectedText());

  PerformMouseDragTo(gfx::Point(200, GetCursorPoint(0).y()));
  PerformMouseRelease(gfx::Point(200, GetCursorPoint(0).y()));
  EXPECT_EQ(u"drag word", GetSelectedText());
}

#if BUILDFLAG(IS_LINUX)
// Verify selection clipboard behavior on text selection.
TEST_F(LabelSelectionTest, SelectionClipboard) {
  label()->SetText(u"Label selection clipboard");
  label()->SizeToPreferredSize();
  ASSERT_TRUE(label()->SetSelectable(true));

  // Verify programmatic modification of selection, does not modify the
  // selection clipboard.
  label()->SelectRange(gfx::Range(2, 5));
  EXPECT_EQ(u"bel", GetSelectedText());
  EXPECT_TRUE(GetClipboardText(ui::ClipboardBuffer::kSelection).empty());

  // Verify text selection using the mouse updates the selection clipboard.
  PerformMousePress(GetCursorPoint(5));
  PerformMouseDragTo(GetCursorPoint(0));
  PerformMouseRelease(GetCursorPoint(0));
  EXPECT_EQ(u"Label", GetSelectedText());
  EXPECT_EQ(u"Label", GetClipboardText(ui::ClipboardBuffer::kSelection));
}
#endif

// Verify that keyboard shortcuts for Copy and Select All work when a selectable
// label is focused.
TEST_F(LabelSelectionTest, KeyboardActions) {
  const std::u16string initial_text = u"Label keyboard actions";
  label()->SetText(initial_text);
  label()->SizeToPreferredSize();
  ASSERT_TRUE(label()->SetSelectable(true));

  PerformClick(gfx::Point());
  EXPECT_EQ(label(), GetFocusedView());

  event_generator()->PressKey(ui::VKEY_A, kControlCommandModifier);
  EXPECT_EQ(initial_text, GetSelectedText());

  event_generator()->PressKey(ui::VKEY_C, kControlCommandModifier);
  EXPECT_EQ(initial_text, GetClipboardText(ui::ClipboardBuffer::kCopyPaste));

  // The selection should get cleared on changing the text, but focus should not
  // be affected.
  const std::u16string new_text = u"Label obscured text";
  label()->SetText(new_text);
  EXPECT_FALSE(label()->HasSelection());
  EXPECT_EQ(label(), GetFocusedView());

  // Obscured labels do not support text selection.
  label()->SetObscured(true);
  EXPECT_FALSE(label()->GetSelectable());
  event_generator()->PressKey(ui::VKEY_A, kControlCommandModifier);
  EXPECT_EQ(std::u16string(), GetSelectedText());
}

// Labels do not register Ctrl+C with the FocusManager, but the focused
// selectable label still copies when the accelerator is delivered to it
// directly, as BrowserView::CutCopyPaste() does for the Chrome menu's Copy.
TEST_F(LabelSelectionTest, CopyAcceleratorNotRegistered) {
  const std::u16string text = u"Label copy accelerator";
  label()->SetText(text);
  label()->SizeToPreferredSize();
  const ui::Accelerator copy_accelerator(ui::VKEY_C, ui::EF_CONTROL_DOWN);
  EXPECT_FALSE(
      widget()->GetFocusManager()->IsAcceleratorRegistered(copy_accelerator));

  ASSERT_TRUE(label()->SetSelectable(true));
  EXPECT_FALSE(
      widget()->GetFocusManager()->IsAcceleratorRegistered(copy_accelerator));

  PerformClick(gfx::Point());
  EXPECT_EQ(label(), GetFocusedView());
  label()->SelectAll();
  // BrowserView::CutCopyPaste() calls these through View.
  View* focused_view = label();
  ASSERT_TRUE(focused_view->CanHandleAccelerators());
  EXPECT_TRUE(focused_view->AcceleratorPressed(copy_accelerator));
  EXPECT_EQ(text, GetClipboardText(ui::ClipboardBuffer::kCopyPaste));
}

// Verify the context menu options are enabled and disabled appropriately.
TEST_F(LabelSelectionTest, ContextMenuContents) {
  label()->SetText(u"Label context menu");
  label()->SizeToPreferredSize();

  // A non-selectable label should not show a context menu and both copy and
  // select-all context menu items should be disabled for it.
  EXPECT_FALSE(IsMenuCommandEnabled(Label::MenuCommands::kCopy));
  EXPECT_FALSE(IsMenuCommandEnabled(Label::MenuCommands::kSelectAll));

  // For a selectable label with no selection, only kSelectAll should be
  // enabled.
  ASSERT_TRUE(label()->SetSelectable(true));
  EXPECT_FALSE(IsMenuCommandEnabled(Label::MenuCommands::kCopy));
  EXPECT_TRUE(IsMenuCommandEnabled(Label::MenuCommands::kSelectAll));

  // For a selectable label with a selection, both copy and select-all should
  // be enabled.
  label()->SelectRange(gfx::Range(0, 4));
  EXPECT_TRUE(IsMenuCommandEnabled(Label::MenuCommands::kCopy));
  EXPECT_TRUE(IsMenuCommandEnabled(Label::MenuCommands::kSelectAll));
  // Ensure unsupported commands are not enabled.
  EXPECT_FALSE(IsMenuCommandEnabled(Label::MenuCommands::kLastCommandId + 1));

  // An obscured label would not show a context menu and both copy and
  // select-all should be disabled for it.
  label()->SetObscured(true);
  EXPECT_FALSE(label()->GetSelectable());
  EXPECT_FALSE(IsMenuCommandEnabled(Label::MenuCommands::kCopy));
  EXPECT_FALSE(IsMenuCommandEnabled(Label::MenuCommands::kSelectAll));
  label()->SetObscured(false);

  // For an empty label, both copy and select-all should be disabled.
  label()->SetText(std::u16string());
  ASSERT_TRUE(label()->SetSelectable(true));
  EXPECT_FALSE(IsMenuCommandEnabled(Label::MenuCommands::kCopy));
  EXPECT_FALSE(IsMenuCommandEnabled(Label::MenuCommands::kSelectAll));
}

}  // namespace views
