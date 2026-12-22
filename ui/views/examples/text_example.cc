// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/text_example.h"

#include <memory>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/combobox/combobox.h"
#include "ui/views/controls/label.h"
#include "ui/views/examples/example_combobox_model.h"
#include "ui/views/examples/example_layout.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/table_layout.h"
#include "ui/views/layout/table_layout_view.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"

namespace views::examples {

namespace {

// Number of columns in the view layout.
constexpr int kNumColumns = 10;

// Toggles bit |flag| on |flags| based on state of |checkbox|.
void SetFlagFromCheckbox(Checkbox* checkbox, int* flags, int flag) {
  if (checkbox->GetChecked()) {
    *flags |= flag;
  } else {
    *flags &= ~flag;
  }
}

}  // namespace

// TextExample's content view, which draws stylized string.
class TextExample::TextExampleView : public View {
  METADATA_HEADER(TextExampleView, View)

 public:
  TextExampleView() {
    SetBorder(CreateSolidBorder(1, ui::kColorFocusableBorderUnfocused));
  }
  TextExampleView(const TextExampleView&) = delete;
  TextExampleView& operator=(const TextExampleView&) = delete;
  ~TextExampleView() override = default;

  void OnPaint(gfx::Canvas* canvas) override {
    View::OnPaint(canvas);
    const gfx::Rect bounds = GetContentsBounds();
    const SkColor color =
        GetColorProvider()->GetColor(ui::kColorTextfieldForeground);
    canvas->DrawStringRectWithFlags(text_, font_list_, color, bounds, flags_);
  }

  int GetFlags() const { return flags_; }
  void SetFlags(int flags) {
    flags_ = flags;
    SchedulePaint();
  }

  void SetText(const std::u16string& text) {
    text_ = text;
    SchedulePaint();
  }

  void SetElide(gfx::ElideBehavior elide) {
    elide_ = elide;
    SchedulePaint();
  }

  int GetStyle() const { return font_list_.GetFontStyle(); }
  void SetStyle(int style) {
    base_font_ = base_font_.DeriveWithStyle(style);
    font_list_ = font_list_.DeriveWithStyle(style);
    SchedulePaint();
  }

  gfx::Font::Weight GetWeight() const { return font_list_.GetFontWeight(); }
  void SetWeight(gfx::Font::Weight weight) {
    font_list_ = base_font_.DeriveWithWeight(weight);
    SchedulePaint();
  }

 private:
  // The font used for drawing the text.
  gfx::FontList font_list_;

  // The font without any bold attributes. Mac font APIs struggle to derive UI
  // fonts from a base font that isn't NORMAL or BOLD.
  gfx::FontList base_font_;

  // The text to draw.
  std::u16string text_;

  // Text flags for passing to |DrawStringRect()|.
  int flags_ = 0;

  // The eliding, fading, or truncating behavior.
  gfx::ElideBehavior elide_ = gfx::NO_ELIDE;
};

BEGIN_METADATA(TextExample, TextExampleView)
END_METADATA

TextExample::TextExample() = default;

TextExample::~TextExample() = default;

void TextExample::CreateExampleView(View* container) {
  auto checkbox = [this](const std::u16string& name,
                         raw_ptr<Checkbox>* address) {
    return Builder<Checkbox>().CopyAddressTo(address).SetText(name).SetCallback(
        base::BindRepeating(&TextExample::UpdateStyle, base::Unretained(this)));
  };

  static constexpr auto kHorizontalAligments =
      std::to_array<const char* const>({
          "Default",
          "Left",
          "Center",
          "Right",
      });
  static constexpr auto kElideBehaviors =
      std::to_array<const char* const>({"Elide", "No Elide"});
  static constexpr auto kPrefixOptions = std::to_array<const char* const>({
      "Default",
      "Show",
      "Hide",
  });
  static constexpr auto kTextExamples = std::to_array<const char* const>({
      "Short",
      "Long",
      "Ampersands",
      "RTL Hebrew",
  });
  static constexpr auto kWeightLabels = std::to_array<const char* const>({
      "Thin",
      "Extra Light",
      "Light",
      "Normal",
      "Medium",
      "Semibold",
      "Bold",
      "Extra Bold",
      "Black",
  });

  Builder<TableLayoutView> table = Builder<TableLayoutView>().AddColumn(
      LayoutAlignment::kStart, LayoutAlignment::kStretch, 0.1f,
      TableLayout::ColumnSize::kUsePreferred, 0, 0);
  for (int i = 0; i < kNumColumns - 1; i++) {
    table.AddColumn(LayoutAlignment::kStretch, LayoutAlignment::kStretch, 0.1f,
                    TableLayout::ColumnSize::kUsePreferred, 0, 0);
  }
  auto add_combobox_row = [this, &table](const std::u16string& name,
                                         base::span<const char* const> items,
                                         void (TextExample::*callback)(),
                                         raw_ptr<Combobox>* address) {
    table.AddChildren(
        Builder<Label>().SetText(name),
        Builder<Combobox>()
            .CopyAddressTo(address)
            .SetOwnedModel(std::make_unique<ExampleComboboxModel>(items))
            .SetProperty(kTableColAndRowSpanKey, gfx::Size(kNumColumns - 1, 1))
            .SetCallback(base::BindRepeating(callback, base::Unretained(this)))
            .SetAccessibleName(name));
  };
  table.AddRows(6, TableLayout::kFixedSize, 0);
  add_combobox_row(u"H-Align", kHorizontalAligments,
                   &TextExample::AlignComboboxChanged, &h_align_cb_);
  add_combobox_row(u"Eliding", kElideBehaviors,
                   &TextExample::ElideComboboxChanged, &eliding_cb_);
  add_combobox_row(u"Prefix", kPrefixOptions,
                   &TextExample::PrefixComboboxChanged, &prefix_cb_);
  add_combobox_row(u"Example Text", kTextExamples,
                   &TextExample::TextComboboxChanged, &text_cb_);
  add_combobox_row(u"Font Weight", kWeightLabels,
                   &TextExample::WeightComboboxChanged, &weight_cb_);
  table.AddChildren(checkbox(u"Multiline", &multiline_checkbox_),
                    checkbox(u"Character Break", &break_checkbox_),
                    checkbox(u"Italic", &italic_checkbox_),
                    checkbox(u"Underline", &underline_checkbox_),
                    checkbox(u"Strike", &strike_checkbox_));

  auto text_view = std::make_unique<TextExampleView>();
  text_view_ = text_view.get();

  Builder<View>(container)
      .AddChild(
          CreateFillingExampleLayout().SetBetweenChildSpacing(20).AddChildren(
              std::move(table),
              Builder<View>(std::move(text_view))
                  .SetProperty(kMarginsKey, gfx::Insets::VH(0, 8))
                  .SetProperty(kBoxLayoutFlexKey,
                               BoxLayoutFlexSpecification())))
      .BuildChildren();

  weight_cb_->SelectValue(u"Normal");
  TextComboboxChanged();  // Sets initial text content.
}

void TextExample::UpdateStyle() {
  int flags = text_view_->GetFlags();
  int style = text_view_->GetStyle();
  SetFlagFromCheckbox(multiline_checkbox_, &flags, gfx::Canvas::MULTI_LINE);
  SetFlagFromCheckbox(break_checkbox_, &flags,
                      gfx::Canvas::CHARACTER_BREAKABLE);
  SetFlagFromCheckbox(italic_checkbox_, &style, gfx::Font::ITALIC);
  SetFlagFromCheckbox(underline_checkbox_, &style, gfx::Font::UNDERLINE);
  SetFlagFromCheckbox(strike_checkbox_, &style, gfx::Font::STRIKE_THROUGH);
  text_view_->SetFlags(flags);
  text_view_->SetStyle(style);
}

void TextExample::AlignComboboxChanged() {
  int flags = text_view_->GetFlags() &
              ~(gfx::Canvas::TEXT_ALIGN_LEFT | gfx::Canvas::TEXT_ALIGN_CENTER |
                gfx::Canvas::TEXT_ALIGN_RIGHT);
  switch (h_align_cb_->GetSelectedIndex().value()) {
    case 0:
      break;
    case 1:
      flags |= gfx::Canvas::TEXT_ALIGN_LEFT;
      break;
    case 2:
      flags |= gfx::Canvas::TEXT_ALIGN_CENTER;
      break;
    case 3:
      flags |= gfx::Canvas::TEXT_ALIGN_RIGHT;
      break;
  }
  text_view_->SetFlags(flags);
}

void TextExample::TextComboboxChanged() {
  switch (text_cb_->GetSelectedIndex().value()) {
    case 0:
      text_view_->SetText(u"The quick brown fox jumps over the lazy dog.");
      break;
    case 1:
      text_view_->SetText(
          u"Lorem ipsum dolor sit amet, consectetur adipisicing elit, sed do "
          u"eiusmod tempor incididunt ut labore et dolore magna aliqua. Ut "
          u"enim ad minim veniam, quis nostrud exercitation ullamco laboris "
          u"nisi ut aliquip ex ea commodo consequat.\n"
          u"Duis aute irure dolor in reprehenderit in voluptate velit esse "
          u"cillum dolore eu fugiat nulla pariatur.\n"
          u"\n"
          u"Excepteur sint occaecat cupidatat non proident, sunt in culpa qui "
          u"officia deserunt mollit anim id est laborum.");
      break;
    case 2:
      text_view_->SetText(u"The quick && &brown fo&x jumps over the lazy dog.");
      break;
    case 3:
      text_view_->SetText(
          u"\x5e9\x5dc\x5d5\x5dd \x5d4\x5e2\x5d5\x5dc\x5dd! "
          u"\x5e9\x5dc\x5d5\x5dd \x5d4\x5e2\x5d5\x5dc\x5dd! "
          u"\x5e9\x5dc\x5d5\x5dd \x5d4\x5e2\x5d5\x5dc\x5dd! "
          u"\x5e9\x5dc\x5d5\x5dd \x5d4\x5e2\x5d5\x5dc\x5dd! "
          u"\x5e9\x5dc\x5d5\x5dd \x5d4\x5e2\x5d5\x5dc\x5dd! "
          u"\x5e9\x5dc\x5d5\x5dd \x5d4\x5e2\x5d5\x5dc\x5dd! "
          u"\x5e9\x5dc\x5d5\x5dd \x5d4\x5e2\x5d5\x5dc\x5dd! "
          u"\x5e9\x5dc\x5d5\x5dd \x5d4\x5e2\x5d5\x5dc\x5dd!");
      break;
  }
}

void TextExample::ElideComboboxChanged() {
  switch (eliding_cb_->GetSelectedIndex().value()) {
    case 0:
      text_view_->SetElide(gfx::ELIDE_TAIL);
      break;
    case 1:
      text_view_->SetElide(gfx::NO_ELIDE);
      break;
  }
}

void TextExample::PrefixComboboxChanged() {
  int flags = text_view_->GetFlags() &
              ~(gfx::Canvas::SHOW_PREFIX | gfx::Canvas::HIDE_PREFIX);
  switch (prefix_cb_->GetSelectedIndex().value()) {
    case 0:
      break;
    case 1:
      flags |= gfx::Canvas::SHOW_PREFIX;
      break;
    case 2:
      flags |= gfx::Canvas::HIDE_PREFIX;
      break;
  }
  text_view_->SetFlags(flags);
}

void TextExample::WeightComboboxChanged() {
  constexpr auto kFontWeights = std::to_array<gfx::Font::Weight>({
      gfx::Font::Weight::THIN,
      gfx::Font::Weight::EXTRA_LIGHT,
      gfx::Font::Weight::LIGHT,
      gfx::Font::Weight::NORMAL,
      gfx::Font::Weight::MEDIUM,
      gfx::Font::Weight::SEMIBOLD,
      gfx::Font::Weight::BOLD,
      gfx::Font::Weight::EXTRA_BOLD,
      gfx::Font::Weight::BLACK,
  });
  text_view_->SetWeight(kFontWeights[weight_cb_->GetSelectedIndex().value()]);
}

}  // namespace views::examples
