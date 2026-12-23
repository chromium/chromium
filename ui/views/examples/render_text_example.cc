// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/render_text_example.h"

#include <stddef.h>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_span.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/combobox_model.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/font.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/gfx/range/range.h"
#include "ui/gfx/render_text.h"
#include "ui/gfx/text_constants.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/combobox/combobox.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/examples/example_layout.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/layout/layout_types.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"

namespace views::examples {

namespace {

template <typename T>
struct NamedValue {
  const char* name;
  T value;
};

template <typename T>
class OptionComboboxModel : public ui::ComboboxModel {
 public:
  explicit OptionComboboxModel(base::span<const NamedValue<T>> options)
      : options_(options) {}

  OptionComboboxModel(const OptionComboboxModel&) = delete;
  OptionComboboxModel& operator=(const OptionComboboxModel&) = delete;

  ~OptionComboboxModel() override = default;

  // ui::ComboboxModel:
  size_t GetItemCount() const override { return options_.size(); }
  std::u16string GetItemAt(size_t index) const override {
    return base::ASCIIToUTF16(options_[index].name);
  }

 private:
  const base::raw_span<const NamedValue<T>> options_;
};

// The controls start at RenderText's defaults for a left-to-right UI.

constexpr auto kSamples = std::to_array<NamedValue<const char16_t*>>({
    {"Short", u"The quick brown fox jumps over the lazy dog."},
    {"Long",
     u"Lorem ipsum dolor sit amet, consectetur adipisicing elit, sed do "
     u"eiusmod tempor incididunt ut labore et dolore magna aliqua. Ut enim ad "
     u"minim veniam, quis nostrud exercitation ullamco laboris nisi ut aliquip "
     u"ex ea commodo consequat."},
    {"Email", u"firstname.lastname@subdomain.example.com"},
    {"RTL Hebrew",
     u"\u05e9\u05dc\u05d5\u05dd \u05d4\u05e2\u05d5\u05dc\u05dd! "
     u"\u05e9\u05dc\u05d5\u05dd \u05d4\u05e2\u05d5\u05dc\u05dd! "
     u"\u05e9\u05dc\u05d5\u05dd \u05d4\u05e2\u05d5\u05dc\u05dd!"},
    {"Mixed bidi",
     u"qwerty \u0627\u0644\u0631\u0626\u064a\u0633\u064a\u0629 asdfgh"},
    {"Multiple lines",
     u"First line\\nSecond line, longer than the first\\nThird line"},
});

constexpr auto kFonts = std::to_array<NamedValue<const char*>>({
    {"Default", nullptr},
    {"sans-serif", "sans-serif"},
    {"serif", "serif"},
    {"monospace", "monospace"},
    {"Roboto", "Roboto"},
    {"Noto Sans", "Noto Sans"},
    {"Noto Serif", "Noto Serif"},
});

constexpr auto kWeights = std::to_array<NamedValue<gfx::Font::Weight>>({
    {"Thin", gfx::Font::Weight::THIN},
    {"Extra Light", gfx::Font::Weight::EXTRA_LIGHT},
    {"Light", gfx::Font::Weight::LIGHT},
    {"Normal", gfx::Font::Weight::NORMAL},
    {"Medium", gfx::Font::Weight::MEDIUM},
    {"Semibold", gfx::Font::Weight::SEMIBOLD},
    {"Bold", gfx::Font::Weight::BOLD},
    {"Extra Bold", gfx::Font::Weight::EXTRA_BOLD},
    {"Black", gfx::Font::Weight::BLACK},
});
constexpr size_t kDefaultWeightIndex = 3;

constexpr auto kColors = std::to_array<NamedValue<std::optional<SkColor>>>({
    {"Default", std::nullopt},
    {"Red", gfx::kGoogleRed600},
    {"Green", gfx::kGoogleGreen600},
    {"Blue", gfx::kGoogleBlue600},
    {"Yellow", gfx::kGoogleYellow600},
});

constexpr auto kRangeColors =
    std::to_array<NamedValue<std::optional<SkColor>>>({
        {"None", std::nullopt},
        {"Red", gfx::kGoogleRed600},
        {"Green", gfx::kGoogleGreen600},
        {"Blue", gfx::kGoogleBlue600},
        {"Yellow", gfx::kGoogleYellow600},
    });

constexpr auto kElideBehaviors = std::to_array<NamedValue<gfx::ElideBehavior>>({
    {"No elide", gfx::NO_ELIDE},
    {"Truncate", gfx::TRUNCATE},
    {"Elide head", gfx::ELIDE_HEAD},
    {"Elide middle", gfx::ELIDE_MIDDLE},
    {"Elide tail", gfx::ELIDE_TAIL},
    {"Elide email", gfx::ELIDE_EMAIL},
    {"Fade tail", gfx::FADE_TAIL},
});

constexpr auto kWhitespaceElisions =
    std::to_array<NamedValue<std::optional<bool>>>({
        {"Default", std::nullopt},
        {"Elide", true},
        {"Keep", false},
    });

// gfx::ELIDE_LONG_WORDS is not listed because RenderText does not support it.
constexpr auto kWordWrapBehaviors =
    std::to_array<NamedValue<gfx::WordWrapBehavior>>({
        {"Ignore long words", gfx::IGNORE_LONG_WORDS},
        {"Truncate long words", gfx::TRUNCATE_LONG_WORDS},
        {"Wrap long words", gfx::WRAP_LONG_WORDS},
    });

constexpr auto kHorizontalAlignments =
    std::to_array<NamedValue<gfx::HorizontalAlignment>>({
        {"Left", gfx::ALIGN_LEFT},
        {"Center", gfx::ALIGN_CENTER},
        {"Right", gfx::ALIGN_RIGHT},
        {"To head", gfx::ALIGN_TO_HEAD},
    });

constexpr auto kVerticalAlignments =
    std::to_array<NamedValue<gfx::VerticalAlignment>>({
        {"Top", gfx::ALIGN_TOP},
        {"Middle", gfx::ALIGN_MIDDLE},
        {"Bottom", gfx::ALIGN_BOTTOM},
    });
constexpr size_t kDefaultVerticalAlignmentIndex = 1;

constexpr int kMaxFontSize = 200;
constexpr int kMaxMaxLines = 100;

// Spacing between rows of controls, and between controls in a row.
constexpr int kSpacing = 8;

// Initial height of the view that draws the text.
constexpr int kTextViewHeight = 160;

template <typename T, size_t N>
const T& GetSelected(const Combobox* combobox,
                     const std::array<NamedValue<T>, N>& options) {
  return options[combobox->GetSelectedIndex().value()].value;
}

// Returns the number in `field`, or `fallback` if it is not a number.
int GetInt(const Textfield* field, int fallback) {
  int value = 0;
  return base::StringToInt(field->GetText(), &value) ? value : fallback;
}

Builder<BoxLayoutView> CreateRow() {
  return Builder<BoxLayoutView>()
      .SetBetweenChildSpacing(kSpacing)
      .SetCrossAxisAlignment(BoxLayout::CrossAxisAlignment::kCenter);
}

template <typename T>
void AddLabeled(Builder<BoxLayoutView>& row,
                const std::u16string& name,
                Builder<T> control) {
  control.SetAccessibleName(name);
  row.AddChildren(Builder<Label>().SetText(name), std::move(control));
}

template <typename T, size_t N>
Builder<Combobox> CreateCombobox(const std::array<NamedValue<T>, N>& options,
                                 base::RepeatingClosure callback,
                                 raw_ptr<Combobox>* address,
                                 size_t selected_index = 0) {
  return Builder<Combobox>()
      .CopyAddressTo(address)
      .SetOwnedModel(std::make_unique<OptionComboboxModel<T>>(options))
      .SetSelectedIndex(selected_index)
      .SetCallback(std::move(callback));
}

Builder<Checkbox> CreateCheckbox(const std::u16string& name,
                                 bool checked,
                                 base::RepeatingClosure callback,
                                 raw_ptr<Checkbox>* address) {
  return Builder<Checkbox>()
      .CopyAddressTo(address)
      .SetText(name)
      .SetChecked(checked)
      .SetCallback(std::move(callback));
}

}  // namespace

// A View that draws a RenderText and outlines its display rect.
class RenderTextExample::RenderTextView : public View {
  METADATA_HEADER(RenderTextView, View)

 public:
  // `update_callback` is run when the bounds or the theme of this view change.
  explicit RenderTextView(base::RepeatingClosure update_callback)
      : update_callback_(std::move(update_callback)) {
    SetBorder(CreateSolidBorder(1, ui::kColorFocusableBorderUnfocused));
  }

  RenderTextView(const RenderTextView&) = delete;
  RenderTextView& operator=(const RenderTextView&) = delete;

  ~RenderTextView() override = default;

  gfx::RenderText* render_text() { return render_text_.get(); }

  // View:
  gfx::Size CalculatePreferredSize(
      const SizeBounds& available_size) const override {
    // The layout stretches this view; this only sets its initial height.
    return {0, kTextViewHeight};
  }

  void OnPaint(gfx::Canvas* canvas) override {
    View::OnPaint(canvas);
    render_text_->Draw(canvas);

    // The display rect can differ from the bounds of this view, so outline it.
    gfx::RectF outline(render_text_->display_rect());
    outline.Inset(0.5f);
    canvas->DrawRect(outline,
                     GetColorProvider()->GetColor(ui::kColorAlertHighSeverity));
  }

  void OnBoundsChanged(const gfx::Rect& previous_bounds) override {
    update_callback_.Run();
  }

  void OnThemeChanged() override {
    View::OnThemeChanged();
    update_callback_.Run();
  }

 private:
  base::RepeatingClosure update_callback_;
  std::unique_ptr<gfx::RenderText> render_text_ =
      gfx::RenderText::CreateRenderText();
};

BEGIN_METADATA(RenderTextExample, RenderTextView)
END_METADATA

RenderTextExample::RenderTextExample() = default;

RenderTextExample::~RenderTextExample() = default;

void RenderTextExample::CreateExampleView(View* container) {
  const base::RepeatingClosure update = base::BindRepeating(
      &RenderTextExample::Update, weak_ptr_factory_.GetWeakPtr());
  const int default_font_size = gfx::FontList().GetFontSize();

  auto create_textfield = [this, &update](const std::u16string& text,
                                          int width_in_chars,
                                          raw_ptr<Textfield>* address) {
    return Builder<Textfield>()
        .CopyAddressTo(address)
        .SetText(text)
        .SetDefaultWidthInChars(width_in_chars)
        .CustomConfigure(base::BindOnce(
            [](std::vector<base::CallbackListSubscription>* subscriptions,
               base::RepeatingClosure callback, Textfield* textfield) {
              subscriptions->push_back(
                  textfield->AddTextChangedCallback(std::move(callback)));
            },
            &subscriptions_, update));
  };

  Builder<BoxLayoutView> text_row = CreateRow();
  AddLabeled(
      text_row, u"Sample",
      CreateCombobox(kSamples,
                     base::BindRepeating(&RenderTextExample::OnSampleChanged,
                                         weak_ptr_factory_.GetWeakPtr()),
                     &sample_cb_));
  AddLabeled(text_row, u"Text (\\n is a newline)",
             create_textfield(kSamples[0].value, 60, &text_field_)
                 .SetProperty(kBoxLayoutFlexKey, BoxLayoutFlexSpecification()));

  Builder<BoxLayoutView> font_row = CreateRow();
  AddLabeled(font_row, u"Font", CreateCombobox(kFonts, update, &font_cb_));
  AddLabeled(font_row, u"Size",
             create_textfield(base::NumberToString16(default_font_size), 4,
                              &font_size_field_));
  AddLabeled(
      font_row, u"Weight",
      CreateCombobox(kWeights, update, &weight_cb_, kDefaultWeightIndex));
  font_row.AddChildren(
      CreateCheckbox(u"Italic", false, update, &italic_checkbox_),
      CreateCheckbox(u"Underline", false, update, &underline_checkbox_),
      CreateCheckbox(u"Strike", false, update, &strike_checkbox_));

  Builder<BoxLayoutView> color_row = CreateRow();
  AddLabeled(color_row, u"Color", CreateCombobox(kColors, update, &color_cb_));
  AddLabeled(color_row, u"Range color",
             CreateCombobox(kRangeColors, update, &range_color_cb_));
  AddLabeled(color_row, u"Start",
             create_textfield(u"4", 4, &color_range_start_field_));
  AddLabeled(color_row, u"End",
             create_textfield(u"12", 4, &color_range_end_field_));

  Builder<BoxLayoutView> elide_row = CreateRow();
  AddLabeled(elide_row, u"Elide",
             CreateCombobox(kElideBehaviors, update, &elide_cb_));
  AddLabeled(
      elide_row, u"Whitespace elision",
      CreateCombobox(kWhitespaceElisions, update, &whitespace_elision_cb_));
  elide_row.AddChild(
      CreateCheckbox(u"Clip to display rect", true, update, &clip_checkbox_));

  Builder<BoxLayoutView> multiline_row = CreateRow();
  multiline_row.AddChild(
      CreateCheckbox(u"Multiline", false, update, &multiline_checkbox_));
  AddLabeled(multiline_row, u"Max lines",
             create_textfield(u"0", 4, &max_lines_field_));
  AddLabeled(multiline_row, u"Word wrap",
             CreateCombobox(kWordWrapBehaviors, update, &word_wrap_cb_));

  Builder<BoxLayoutView> align_row = CreateRow();
  AddLabeled(align_row, u"Horizontal alignment",
             CreateCombobox(kHorizontalAlignments, update, &h_align_cb_));
  AddLabeled(align_row, u"Vertical alignment",
             CreateCombobox(kVerticalAlignments, update, &v_align_cb_,
                            kDefaultVerticalAlignmentIndex));
  align_row.AddChild(
      CreateCheckbox(u"Cursor enabled", true, update, &cursor_checkbox_));

  Builder<BoxLayoutView> rect_row = CreateRow();
  rect_row.AddChild(CreateCheckbox(u"Display rect fills the view", true, update,
                                   &fit_checkbox_));
  AddLabeled(rect_row, u"Display rect X",
             create_textfield(u"20", 5, &rect_x_field_));
  AddLabeled(rect_row, u"Y", create_textfield(u"20", 5, &rect_y_field_));
  AddLabeled(rect_row, u"Width",
             create_textfield(u"300", 5, &rect_width_field_));
  AddLabeled(rect_row, u"Height",
             create_textfield(u"60", 5, &rect_height_field_));

  Builder<BoxLayoutView> offset_row = CreateRow();
  AddLabeled(offset_row, u"Display offset X",
             create_textfield(u"0", 5, &offset_x_field_));
  AddLabeled(offset_row, u"Y (top vertical alignment only)",
             create_textfield(u"0", 5, &offset_y_field_));

  auto text_view = std::make_unique<RenderTextView>(update);
  text_view_ = text_view.get();

  Builder<View>(container)
      .AddChild(
          CreateFillingExampleLayout()
              .SetBetweenChildSpacing(kSpacing)
              .AddChildren(std::move(text_row), std::move(font_row),
                           std::move(color_row), std::move(elide_row),
                           std::move(multiline_row), std::move(align_row),
                           std::move(rect_row), std::move(offset_row),
                           Builder<Label>()
                               .CopyAddressTo(&status_label_)
                               .SetMultiLine(true)
                               .SetHorizontalAlignment(gfx::ALIGN_LEFT),
                           Builder<View>(std::move(text_view))
                               .SetProperty(kBoxLayoutFlexKey,
                                            BoxLayoutFlexSpecification())))
      .BuildChildren();

  Update();
}

void RenderTextExample::OnSampleChanged() {
  // Changing the text runs Update().
  text_field_->SetText(GetSelected(sample_cb_, kSamples));
}

void RenderTextExample::Update() {
  // Colors need a widget. `text_view_` runs this again once it has one.
  if (!text_view_->GetWidget()) {
    return;
  }
  gfx::RenderText* render_text = text_view_->render_text();

  // Text. SetText() clears colors and styles applied to ranges, so it comes
  // first.
  std::u16string text(text_field_->GetText());
  base::ReplaceSubstringsAfterOffset(&text, 0, u"\\n", u"\n");
  render_text->SetText(text);

  // Font. SetFontList() resets the weight and the styles, so they come after.
  const gfx::FontList default_font_list;
  const int font_size =
      std::clamp(GetInt(font_size_field_, default_font_list.GetFontSize()), 1,
                 kMaxFontSize);
  const char* font_name = GetSelected(font_cb_, kFonts);
  render_text->SetFontList(
      font_name ? gfx::FontList({font_name}, gfx::Font::NORMAL, font_size,
                                gfx::Font::Weight::NORMAL)
                : default_font_list.DeriveWithSizeDelta(
                      font_size - default_font_list.GetFontSize()));
  render_text->SetWeight(GetSelected(weight_cb_, kWeights));
  render_text->SetStyle(gfx::TEXT_STYLE_ITALIC, italic_checkbox_->GetChecked());
  render_text->SetStyle(gfx::TEXT_STYLE_UNDERLINE,
                        underline_checkbox_->GetChecked());
  render_text->SetStyle(gfx::TEXT_STYLE_STRIKE, strike_checkbox_->GetChecked());

  // Color.
  render_text->SetColor(GetSelected(color_cb_, kColors)
                            .value_or(text_view_->GetColorProvider()->GetColor(
                                ui::kColorLabelForeground)));
  const std::optional<SkColor> range_color =
      GetSelected(range_color_cb_, kRangeColors);
  color_range_start_field_->SetEnabled(range_color.has_value());
  color_range_end_field_->SetEnabled(range_color.has_value());
  const size_t range_start = std::min(
      static_cast<size_t>(std::max(GetInt(color_range_start_field_, 0), 0)),
      text.length());
  const size_t range_end = std::min(
      static_cast<size_t>(std::max(GetInt(color_range_end_field_, 0), 0)),
      text.length());
  if (range_color && range_start < range_end) {
    render_text->ApplyColor(*range_color, gfx::Range(range_start, range_end));
  }

  // Eliding and line breaking.
  render_text->SetElideBehavior(GetSelected(elide_cb_, kElideBehaviors));
  render_text->SetWhitespaceElision(
      GetSelected(whitespace_elision_cb_, kWhitespaceElisions));
  render_text->SetMultiline(multiline_checkbox_->GetChecked());
  render_text->SetMaxLines(
      std::clamp(GetInt(max_lines_field_, 0), 0, kMaxMaxLines));
  render_text->SetWordWrapBehavior(
      GetSelected(word_wrap_cb_, kWordWrapBehaviors));

  // Alignment, cursor and clipping.
  const gfx::VerticalAlignment vertical_alignment =
      GetSelected(v_align_cb_, kVerticalAlignments);
  render_text->SetHorizontalAlignment(
      GetSelected(h_align_cb_, kHorizontalAlignments));
  render_text->SetVerticalAlignment(vertical_alignment);
  render_text->SetCursorEnabled(cursor_checkbox_->GetChecked());
  render_text->set_clip_to_display_rect(clip_checkbox_->GetChecked());

  // Display rect.
  const bool fit = fit_checkbox_->GetChecked();
  rect_x_field_->SetEnabled(!fit);
  rect_y_field_->SetEnabled(!fit);
  rect_width_field_->SetEnabled(!fit);
  rect_height_field_->SetEnabled(!fit);
  const gfx::Rect display_rect =
      fit ? text_view_->GetContentsBounds()
          : gfx::Rect(GetInt(rect_x_field_, 0), GetInt(rect_y_field_, 0),
                      std::max(GetInt(rect_width_field_, 0), 0),
                      std::max(GetInt(rect_height_field_, 0), 0));
  render_text->SetDisplayRect(display_rect);

  // Display offset. This comes last because RenderText clamps the offset
  // using the text, the font, the alignment and the display rect. RenderText
  // only accepts a vertical offset when the text is aligned to the top.
  const bool has_vertical_offset = vertical_alignment == gfx::ALIGN_TOP;
  offset_y_field_->SetEnabled(has_vertical_offset);
  const gfx::Vector2d display_offset(
      GetInt(offset_x_field_, 0),
      has_vertical_offset ? GetInt(offset_y_field_, 0) : 0);
  render_text->SetDisplayOffset(display_offset);

  status_label_->SetText(base::UTF8ToUTF16(base::StringPrintf(
      "Display rect: %s    Display offset: requested %s, actual %s\n"
      "String size: %s    Content width: %d    Lines: %zu    "
      "Text length: %zu, displayed: %zu",
      display_rect.ToString().c_str(), display_offset.ToString().c_str(),
      render_text->GetUpdatedDisplayOffset().ToString().c_str(),
      render_text->GetStringSize().ToString().c_str(),
      render_text->GetContentWidth(), render_text->GetNumLines(), text.length(),
      render_text->GetDisplayText().length())));

  text_view_->SchedulePaint();
}

}  // namespace views::examples
