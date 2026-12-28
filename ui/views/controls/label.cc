// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/controls/label.h"

#include <stddef.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

#include "base/feature_list.h"
#include "base/i18n/rtl.h"
#include "base/strings/string_split.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/platform/ax_platform.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/default_style.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/menu_source_type.mojom-forward.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_variant.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/render_text.h"
#include "ui/gfx/text_elider.h"
#include "ui/gfx/text_utils.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/accessibility/views_utilities_aura.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/property_effects.h"
#include "ui/views/selection_controller.h"
#include "ui/views/style/typography_provider.h"
#include "ui/views/views_features.h"

namespace {

// An enum giving different RenderText properties unique keys for the
// OnPropertyChanged call.
enum LabelPropertyKey {
  kLabelText = 1,
  kLabelShadows,
  kLabelHorizontalAlignment,
  kLabelVerticalAlignment,
  kLabelLineHeight,
  kLabelObscured,
  kLabelAllowCharacterBreak,
  kAccessibleTextOffsets,
};

bool IsOpaque(SkColor color) {
  return SkColorGetA(color) == SK_AlphaOPAQUE;
}

}  // namespace

namespace views {

DEFINE_OWNED_UI_CLASS_PROPERTY_KEY(CascadingProperty<SkColor>,
                                   kCascadingLabelEnabledColor)

Label::Label(std::u16string_view text)
    : Label(text, style::CONTEXT_LABEL, style::STYLE_PRIMARY) {}

Label::Label(std::u16string_view text,
             int text_context,
             int text_style,
             gfx::DirectionalityMode directionality_mode)
    : text_context_(text_context),
      text_style_(text_style),
      context_menu_contents_(this) {
  Init(text, TypographyProvider::Get().GetFont(text_context, text_style),
       directionality_mode);
}

Label::Label(std::u16string_view text, const CustomFont& font)
    : text_context_(style::CONTEXT_LABEL),
      text_style_(style::STYLE_PRIMARY),
      context_menu_contents_(this) {
  Init(text, font.font_list, gfx::DirectionalityMode::DIRECTIONALITY_FROM_TEXT);
}

Label::~Label() = default;

// static
const gfx::FontList& Label::GetDefaultFontList() {
  return TypographyProvider::Get().GetFont(style::CONTEXT_LABEL,
                                           style::STYLE_PRIMARY);
}

const gfx::FontList& Label::font_list() const {
  return full_text_->font_list();
}

void Label::SetFontList(const gfx::FontList& font_list) {
  full_text_->SetFontList(font_list);
  ClearDisplayText();
  PreferredSizeChanged();
}

std::u16string_view Label::GetText() const {
  return full_text_->text();
}

void Label::SetText(std::u16string_view new_text) {
  // Compare with the raw text ("&New" and u"New" have the same
  // GetText() but a different mnemonic).
  if (new_text == raw_text_) {
    return;
  }

  raw_text_ = std::u16string(new_text);
  UpdateText();
}

void Label::UpdateText() {
  std::u16string new_text = raw_text_;
  mnemonic_range_ = gfx::Range::InvalidRange();
  if (mnemonic_mode_ != MnemonicMode::kNone) {
    int mnemonic_position = -1;
    int mnemonic_span = 0;
    new_text = gfx::LocateAndRemoveAcceleratorChar(
        raw_text_, &mnemonic_position, &mnemonic_span);
    if (mnemonic_position >= 0) {
      const size_t start = static_cast<size_t>(mnemonic_position);
      mnemonic_range_ =
          gfx::Range(start, start + static_cast<size_t>(mnemonic_span));
    }
  }

  const std::u16string current_text(GetText());
  const std::u16string obscured_previous_text =
      GetObscured() ? GetAccessibleText() : std::u16string();
  const std::u16string_view previous_accessible_text =
      GetObscured() ? std::u16string_view(obscured_previous_text)
                    : std::u16string_view(current_text);
  full_text_->SetText(new_text);
  ClearDisplayText();

  OnPropertyChanged(
      ui::metadata::MakeUniquePropertyKey(&full_text_, kLabelText),
      PropertyEffects::kPreferredSizeChanged);

  // The accessibility updates will cause the display text to be rebuilt and the
  // `stored_selection_range_` to be reapplied. Ensure that we cleared it before
  // running the accessibility updates.
  stored_selection_range_ = gfx::Range::InvalidRange();
  UpdateAccessibleName(previous_accessible_text);

  // If we were previously using the label's text as the tooltip text,
  // we must make sure to update it. The existing behavior is to call
  // SetCustomTooltipText with an empty string if we want to use the default
  // behavior of using the label's text as the tooltip text.
  if (current_text == GetTooltipText()) {
    SetCustomTooltipText(std::u16string());
  }

#if BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)
  MaybeRefreshAccessibleTextOffsets();
#endif  // BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)
  OnDisplayTextTruncation();
}

std::u16string Label::GetAccessibleText() const {
  if (GetObscured()) {
    return std::u16string(GetText().size(),
                          gfx::RenderText::kPasswordReplacementChar);
  }
  return std::u16string(GetText());
}

void Label::UpdateAccessibleName(std::u16string_view previous_accessible_text) {
  const std::u16string cached_name = GetViewAccessibility().GetCachedName();
  if (!cached_name.empty() && cached_name != previous_accessible_text) {
    return;
  }
  std::u16string accessible_text = GetAccessibleText();
  if (accessible_text.empty()) {
    GetViewAccessibility().SetName(
        std::u16string(), ax::mojom::NameFrom::kAttributeExplicitlyEmpty);
  } else {
    GetViewAccessibility().SetName(std::move(accessible_text));
  }
}

void Label::AdjustAccessibleName(std::u16string& new_name,
                                 ax::mojom::NameFrom& name_from) {
  if (new_name.empty()) {
    new_name = GetAccessibleText();
  }
}

int Label::GetTextContext() const {
  return text_context_;
}

void Label::SetTextContext(int text_context) {
  if (text_context == text_context_) {
    return;
  }
  text_context_ = text_context;
  full_text_->SetFontList(
      TypographyProvider::Get().GetFont(text_context_, text_style_));
  full_text_->SetMinLineHeight(GetLineHeight());
  ClearDisplayText();
  if (GetWidget()) {
    UpdateColorsFromTheme();
  }

  GetViewAccessibility().SetRole(text_context_ == style::CONTEXT_DIALOG_TITLE
                                     ? ax::mojom::Role::kTitleBar
                                     : ax::mojom::Role::kStaticText);

  OnPropertyChanged(&text_context_, PropertyEffects::kPreferredSizeChanged);
}

int Label::GetTextStyle() const {
  return text_style_;
}

void Label::SetTextStyle(int style) {
  if (style == text_style_) {
    return;
  }

  text_style_ = style;
  ApplyBaselineTextStyle();
}

void Label::ApplyBaselineTextStyle() {
  full_text_->SetFontList(
      TypographyProvider::Get().GetFont(text_context_, text_style_));
  full_text_->SetMinLineHeight(GetLineHeight());
  ClearDisplayText();
  if (GetWidget()) {
    UpdateColorsFromTheme();
  }
  OnPropertyChanged(&text_style_, PropertyEffects::kPreferredSizeChanged);
}

void Label::SetTextStyleRange(int style, const gfx::Range& range) {
  if (style == text_style_ || !range.IsValid() || range.is_empty() ||
      !gfx::Range(0, GetText().size()).Contains(range)) {
    return;
  }

  const auto& typography_provider = TypographyProvider::Get();
  const auto details = typography_provider.GetFontDetails(text_context_, style);
  // This function is not prepared to handle style requests that vary by
  // anything other than weight.
  CHECK_EQ(
      details.typeface,
      typography_provider.GetFontDetails(text_context_, text_style_).typeface,
      base::NotFatalUntil::M163);
  CHECK_EQ(
      details.size_delta,
      typography_provider.GetFontDetails(text_context_, text_style_).size_delta,
      base::NotFatalUntil::M163);
  full_text_->ApplyWeight(details.weight, range);
  ClearDisplayText();
  PreferredSizeChanged();
}

Label::MnemonicMode Label::GetMnemonicMode() const {
  return mnemonic_mode_;
}

void Label::SetMnemonicMode(MnemonicMode mode) {
  if (mode == mnemonic_mode_) {
    return;
  }

  // The text only changes when switching to or from kNone. Between kHide and
  // kUnderline, only the underline changes.
  const bool text_changes =
      mode == MnemonicMode::kNone || mnemonic_mode_ == MnemonicMode::kNone;
  mnemonic_mode_ = mode;
  if (text_changes) {
    UpdateText();
  } else {
    ClearDisplayText();
  }
  OnPropertyChanged(&mnemonic_mode_, PropertyEffects::kPaint);
}

bool Label::GetAutoColorReadabilityEnabled() const {
  return auto_color_readability_enabled_;
}

void Label::SetAutoColorReadabilityEnabled(
    bool auto_color_readability_enabled) {
  if (auto_color_readability_enabled_ == auto_color_readability_enabled) {
    return;
  }
  auto_color_readability_enabled_ = auto_color_readability_enabled;
  RecalculateColors();
  OnPropertyChanged(&auto_color_readability_enabled_, PropertyEffects::kPaint);
}

SkColor Label::GetEnabledColor() const {
  return actual_enabled_color_;
}

void Label::SetEnabledColor(ui::ColorVariant color) {
  if (requested_enabled_color_ == color) {
    return;
  }

  requested_enabled_color_ = color;
  if (GetWidget()) {
    UpdateColorsFromTheme();
  } else {
    RecalculateColors();
  }

  OnPropertyChanged(&requested_enabled_color_, PropertyEffects::kPaint);
}

std::optional<ui::ColorVariant> Label::GetRequestedEnabledColor() const {
  return requested_enabled_color_;
}

SkColor Label::GetBackgroundColor() const {
  return actual_background_color_;
}

void Label::SetBackgroundColor(ui::ColorVariant color) {
  if (requested_background_color_ == color) {
    return;
  }

  requested_background_color_ = color;
  if (GetWidget()) {
    UpdateColorsFromTheme();
  } else {
    RecalculateColors();
  }

  OnPropertyChanged(&requested_background_color_, PropertyEffects::kPaint);
}

SkColor Label::GetSelectionTextColor() const {
  return actual_selection_text_color_;
}

void Label::SetSelectionTextColor(SkColor color) {
  if (selection_text_color_set_ && requested_selection_text_color_ == color) {
    return;
  }
  requested_selection_text_color_ = color;
  selection_text_color_set_ = true;
  RecalculateColors();
  OnPropertyChanged(&requested_selection_text_color_, PropertyEffects::kPaint);
}

SkColor Label::GetSelectionBackgroundColor() const {
  return selection_background_color_;
}

void Label::SetSelectionBackgroundColor(SkColor color) {
  if (selection_background_color_set_ && selection_background_color_ == color) {
    return;
  }
  selection_background_color_ = color;
  selection_background_color_set_ = true;
  RecalculateColors();
  OnPropertyChanged(&selection_background_color_, PropertyEffects::kPaint);
}

const gfx::ShadowValues& Label::GetShadows() const {
  return full_text_->shadows();
}

void Label::SetShadows(const gfx::ShadowValues& shadows) {
  if (full_text_->shadows() == shadows) {
    return;
  }
  full_text_->set_shadows(shadows);
  ClearDisplayText();
  OnPropertyChanged(
      ui::metadata::MakeUniquePropertyKey(&full_text_, kLabelShadows),
      PropertyEffects::kPreferredSizeChanged);
}

bool Label::GetSubpixelRenderingEnabled() const {
  return subpixel_rendering_enabled_;
}

void Label::SetSubpixelRenderingEnabled(bool subpixel_rendering_enabled) {
  if (subpixel_rendering_enabled_ == subpixel_rendering_enabled) {
    return;
  }
  subpixel_rendering_enabled_ = subpixel_rendering_enabled;
  ApplyTextColors();
  OnPropertyChanged(&subpixel_rendering_enabled_, PropertyEffects::kPaint);
}

bool Label::GetSkipSubpixelRenderingOpacityCheck() const {
  return skip_subpixel_rendering_opacity_check_;
}

void Label::SetSkipSubpixelRenderingOpacityCheck(
    bool skip_subpixel_rendering_opacity_check) {
  if (skip_subpixel_rendering_opacity_check_ ==
      skip_subpixel_rendering_opacity_check) {
    return;
  }
  skip_subpixel_rendering_opacity_check_ =
      skip_subpixel_rendering_opacity_check;
  OnPropertyChanged(&skip_subpixel_rendering_opacity_check_,
                    PropertyEffects::kNone);
}

gfx::HorizontalAlignment Label::GetHorizontalAlignment() const {
  return full_text_->horizontal_alignment();
}

void Label::SetHorizontalAlignment(gfx::HorizontalAlignment alignment) {
  alignment = gfx::MaybeFlipForRTL(alignment);
  if (GetHorizontalAlignment() == alignment) {
    return;
  }
  full_text_->SetHorizontalAlignment(alignment);
  ClearDisplayText();
  OnPropertyChanged(ui::metadata::MakeUniquePropertyKey(
                        &full_text_, kLabelHorizontalAlignment),
                    PropertyEffects::kPaint);
#if BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)
  MaybeRefreshAccessibleTextOffsets();
#endif  // BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)
  OnDisplayTextTruncation();
}

gfx::VerticalAlignment Label::GetVerticalAlignment() const {
  return full_text_->vertical_alignment();
}

void Label::SetVerticalAlignment(gfx::VerticalAlignment alignment) {
  if (GetVerticalAlignment() == alignment) {
    return;
  }
  full_text_->SetVerticalAlignment(alignment);
  ClearDisplayText();
  OnPropertyChanged(
      ui::metadata::MakeUniquePropertyKey(&full_text_, kLabelVerticalAlignment),
      PropertyEffects::kPaint);
}

int Label::GetLineHeight() const {
  // TODO(pkasting): If we can replace SetFontList() with context/style setter
  // calls, we can eliminate the reference to font_list().GetHeight() here.
  return line_height_.value_or(std::max(
      TypographyProvider::Get().GetLineHeight(text_context_, text_style_),
      font_list().GetHeight()));
}

void Label::SetLineHeight(int line_height) {
  if (line_height_ == line_height) {
    return;
  }
  line_height_ = line_height;
  full_text_->SetMinLineHeight(line_height);
  ClearDisplayText();
  OnPropertyChanged(
      ui::metadata::MakeUniquePropertyKey(&full_text_, kLabelLineHeight),
      PropertyEffects::kPreferredSizeChanged);
}

bool Label::GetMultiLine() const {
  return multi_line_;
}

void Label::SetMultiLine(bool multi_line) {
  CHECK(!multi_line || (elide_behavior_ == gfx::ELIDE_TAIL ||
                        elide_behavior_ == gfx::NO_ELIDE),
        base::NotFatalUntil::M163);
  if (this->GetMultiLine() == multi_line) {
    return;
  }
  multi_line_ = multi_line;
  // `max_width_` and `max_width_single_line_` are mutually exclusive.
  max_width_single_line_ = 0;
  full_text_->SetMultiline(multi_line);
  ClearDisplayText();
  OnPropertyChanged(&multi_line_, PropertyEffects::kPreferredSizeChanged);
}

size_t Label::GetMaxLines() const {
  return max_lines_;
}

void Label::SetMaxLines(size_t max_lines) {
  if (max_lines_ == max_lines) {
    return;
  }
  max_lines_ = max_lines;
  OnPropertyChanged(&max_lines_, PropertyEffects::kPreferredSizeChanged);
}

bool Label::GetObscured() const {
  return full_text_->obscured();
}

void Label::SetObscured(bool obscured) {
  if (this->GetObscured() == obscured) {
    return;
  }
  const std::u16string previous_accessible_text = GetAccessibleText();
  full_text_->SetObscured(obscured);
  ClearDisplayText();
  if (obscured) {
    SetSelectable(false);
  }

  UpdateTooltipText();

  GetViewAccessibility().SetIsProtected(obscured);
  UpdateAccessibleName(previous_accessible_text);

  OnPropertyChanged(
      ui::metadata::MakeUniquePropertyKey(&full_text_, kLabelObscured),
      PropertyEffects::kPreferredSizeChanged);
#if BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)
  // Since the text might be obscured, we need to make sure we recalculate the
  // offsets if needed.
  ax_name_used_to_compute_offsets_.clear();
  MaybeRefreshAccessibleTextOffsets();
#endif  // BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)
  OnDisplayTextTruncation();
}

bool Label::IsDisplayTextClipped() const {
  MaybeBuildDisplayText();
  if (!full_text_ || full_text_->text().empty()) {
    return false;
  }
  auto text_bounds = GetTextBounds();
  return text_bounds.width() > GetContentsBounds().width() ||
         text_bounds.height() > GetContentsBounds().height();
}

bool Label::IsDisplayTextTruncated() const {
  MaybeBuildDisplayText();
  if (!full_text_ || full_text_->text().empty()) {
    return false;
  }
  return (display_text_ &&
          display_text_->text() != display_text_->GetDisplayText()) ||
         IsDisplayTextClipped();
}

bool Label::GetAllowCharacterBreak() const {
  return full_text_->word_wrap_behavior() == gfx::WRAP_LONG_WORDS;
}

void Label::SetAllowCharacterBreak(bool allow_character_break) {
  const gfx::WordWrapBehavior behavior =
      allow_character_break ? gfx::WRAP_LONG_WORDS : gfx::TRUNCATE_LONG_WORDS;
  if (full_text_->word_wrap_behavior() == behavior) {
    return;
  }
  full_text_->SetWordWrapBehavior(behavior);
  ClearDisplayText();
  OnPropertyChanged(ui::metadata::MakeUniquePropertyKey(
                        &full_text_, kLabelAllowCharacterBreak),
                    PropertyEffects::kPreferredSizeChanged);
}

size_t Label::GetTextIndexOfLine(size_t line) const {
  return full_text_->GetTextIndexOfLine(line);
}

void Label::SetTruncateLength(size_t truncate_length) {
  return full_text_->set_truncate_length(truncate_length);
}

gfx::ElideBehavior Label::GetElideBehavior() const {
  return elide_behavior_;
}

void Label::SetElideBehavior(gfx::ElideBehavior elide_behavior) {
  CHECK(!GetMultiLine() || (elide_behavior == gfx::ELIDE_TAIL ||
                            elide_behavior == gfx::NO_ELIDE),
        base::NotFatalUntil::M163);
  if (elide_behavior_ == elide_behavior) {
    return;
  }
  elide_behavior_ = elide_behavior;
  UpdateFullTextElideBehavior();

  ClearDisplayText();
  OnPropertyChanged(&elide_behavior_, PropertyEffects::kPreferredSizeChanged);
#if BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)
  // Even though the elided behavior will not change the accessible name, it
  // might change the offsets so we must make sure to recompute them if needed.
  ax_name_used_to_compute_offsets_.clear();
  MaybeRefreshAccessibleTextOffsets();
#endif  // BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)
  OnDisplayTextTruncation();
}

void Label::SetDirectionalityMode(gfx::DirectionalityMode mode) {
  full_text_->SetDirectionalityMode(mode);
}

gfx::DirectionalityMode Label::GetDirectionalityMode() const {
  return full_text_->directionality_mode();
}

void Label::SetCustomTooltipText(std::u16string_view tooltip_text) {
  custom_tooltip_text_ = std::u16string(tooltip_text);

  UpdateTooltipText();
}

void Label::UpdateTooltipText() {
  if (GetHandlesTooltips()) {
    SetTooltipText(std::u16string(GetComputedTooltip()));
    suppressed_tooltip_text_.clear();
  } else {
    SetTooltipText(std::u16string());
    suppressed_tooltip_text_ = GetComputedTooltip();
  }

  if (label_tooltip_text_changed_callback_) {
    label_tooltip_text_changed_callback_.Run();
  }
}

std::u16string_view Label::GetComputedTooltip() {
  if (GetObscured()) {
    return {};
  }

  if (!custom_tooltip_text_.empty()) {
    return custom_tooltip_text_;
  }

  if (ShouldShowDefaultTooltip()) {
    // Not `full_text_->GetDisplayText()`: it is elided when there is a maximum
    // single-line width, but the tooltip should show the full text.
    return GetText();
  }

  return {};
}

bool Label::GetHandlesTooltips() const {
  return handles_tooltips_;
}

void Label::SetHandlesTooltips(bool enabled) {
  if (handles_tooltips_ == enabled) {
    return;
  }
  handles_tooltips_ = enabled;

  UpdateTooltipText();
  OnPropertyChanged(&handles_tooltips_, PropertyEffects::kNone);
}

int Label::GetFixedWidth() const {
  return fixed_width_;
}

void Label::SizeToFit(int fixed_width) {
  CHECK(GetMultiLine(), base::NotFatalUntil::M163);
  CHECK_EQ(0, max_width_, base::NotFatalUntil::M163);
  fixed_width_ = fixed_width;
  SizeToPreferredSize();
}

int Label::GetMaximumWidth() const {
  return max_width_;
}

void Label::SetMaximumWidth(int max_width) {
  CHECK(GetMultiLine(), base::NotFatalUntil::M163);
  CHECK_EQ(0, fixed_width_, base::NotFatalUntil::M163);
  if (max_width_ == max_width) {
    return;
  }
  max_width_ = max_width;
  OnPropertyChanged(&max_width_, PropertyEffects::kPreferredSizeChanged);
}

void Label::SetMaximumWidthSingleLine(int max_width) {
  CHECK(!GetMultiLine(), base::NotFatalUntil::M163);
  if (max_width_single_line_ == max_width) {
    return;
  }
  max_width_single_line_ = max_width;
  UpdateFullTextElideBehavior();
  OnPropertyChanged(&max_width_single_line_,
                    PropertyEffects::kPreferredSizeChanged);
}

bool Label::GetCollapseWhenHidden() const {
  return collapse_when_hidden_;
}

void Label::SetCollapseWhenHidden(bool value) {
  if (collapse_when_hidden_ == value) {
    return;
  }
  collapse_when_hidden_ = value;
  OnPropertyChanged(&collapse_when_hidden_,
                    PropertyEffects::kPreferredSizeChanged);
}

size_t Label::GetRequiredLines() const {
  return full_text_->GetNumLines();
}

std::u16string_view Label::GetDisplayTextForTesting() const {
  MaybeBuildDisplayText();
  return display_text_ ? display_text_->GetDisplayText()
                       : std::u16string_view();
}

base::i18n::TextDirection Label::GetTextDirectionForTesting() {
  return full_text_->GetDisplayTextDirection();
}

bool Label::IsSelectionSupported() const {
  return !GetObscured();
}

bool Label::GetSelectable() const {
  return !!selection_controller_;
}

bool Label::SetSelectable(bool value) {
  if (value == GetSelectable()) {
    return true;
  }

  if (!value) {
    ClearSelection();
    stored_selection_range_ = gfx::Range::InvalidRange();
    selection_controller_.reset();
    return true;
  }

  CHECK(!stored_selection_range_.IsValid(), base::NotFatalUntil::M163);
  if (!IsSelectionSupported()) {
    return false;
  }

  selection_controller_ = std::make_unique<SelectionController>(this);
  return true;
}

bool Label::HasSelection() const {
  const gfx::RenderText* render_text = GetRenderTextForSelectionController();
  return render_text ? !render_text->selection().is_empty() : false;
}

bool Label::HasFullSelection() const {
  const gfx::RenderText* render_text = GetRenderTextForSelectionController();
  return render_text
             ? render_text->selection().length() == render_text->text().length()
             : false;
}

void Label::SelectAll() {
  gfx::RenderText* render_text = GetRenderTextForSelectionController();
  if (!render_text) {
    return;
  }
  render_text->SelectAll(false);
  SchedulePaint();
}

void Label::ClearSelection() {
  gfx::RenderText* render_text = GetRenderTextForSelectionController();
  if (!render_text) {
    return;
  }
  render_text->ClearSelection();
  SchedulePaint();
}

void Label::SelectRange(const gfx::Range& range) {
  gfx::RenderText* render_text = GetRenderTextForSelectionController();
  if (render_text && render_text->SelectRange(range)) {
    SchedulePaint();
  }
}

std::vector<gfx::Rect> Label::GetSubstringBounds(const gfx::Range& range) {
  auto substring_bounds = full_text_->GetSubstringBounds(range);
  for (auto& bound : substring_bounds) {
    bound.Offset(GetInsets().left(), GetInsets().top());
  }
  return substring_bounds;
}

base::CallbackListSubscription Label::AddTextChangedCallback(
    views::PropertyChangedCallback callback) {
  return AddPropertyChangedCallback(
      ui::metadata::MakeUniquePropertyKey(&full_text_, kLabelText),
      std::move(callback));
}

base::CallbackListSubscription Label::AddTextContextChangedCallback(
    views::PropertyChangedCallback callback) {
  return AddPropertyChangedCallback(&text_context_, std::move(callback));
}

int Label::GetBaseline() const {
  return GetInsets().top() + font_list().GetBaseline();
}

gfx::Size Label::CalculatePreferredSize(
    const SizeBounds& available_size) const {
  // Return a size of (0, 0) if the label is not visible and if the
  // |collapse_when_hidden_| flag is set.
  // TODO(munjal): This logic probably belongs to the View class. But for now,
  // put it here since putting it in View class means all inheriting classes
  // need to respect the |collapse_when_hidden_| flag.
  if (!GetVisible() && collapse_when_hidden_) {
    return gfx::Size();
  }

  if (GetMultiLine() && fixed_width_ != 0 && !GetText().empty()) {
    return gfx::Size(fixed_width_, GetLabelHeightForWidth(fixed_width_));
  }

  gfx::Size size(GetBoundedTextSize(available_size));
  const gfx::Insets insets = GetInsets();
  size.Enlarge(insets.width(), insets.height());

  if (GetMultiLine() && max_width_ != 0 && max_width_ < size.width()) {
    return gfx::Size(max_width_, GetLabelHeightForWidth(max_width_));
  }

  if (GetMultiLine() && GetMaxLines() > 0) {
    return gfx::Size(size.width(), GetLabelHeightForWidth(size.width()));
  }
  return size;
}

gfx::Size Label::GetMinimumSize() const {
  if (!GetVisible() && collapse_when_hidden_) {
    return gfx::Size();
  }

  // Always reserve vertical space for at least one line.
  gfx::Size size(0, GetLineHeight());
  if (elide_behavior_ == gfx::ELIDE_HEAD ||
      elide_behavior_ == gfx::ELIDE_MIDDLE ||
      elide_behavior_ == gfx::ELIDE_TAIL ||
      elide_behavior_ == gfx::ELIDE_EMAIL) {
    size.set_width(
        gfx::Canvas::GetStringWidth(gfx::kEllipsisUTF16, font_list()));
  }

  if (!GetMultiLine()) {
    if (elide_behavior_ == gfx::NO_ELIDE) {
      // If elision is disabled on single-line Labels, use text size as minimum.
      // This is OK because clients can use |gfx::ElideBehavior::TRUNCATE|
      // to get a non-eliding Label that should size itself less aggressively.
      size.SetToMax(GetTextSize());
    } else {
      size.SetToMin(GetTextSize());
    }
  }

  size.Enlarge(GetInsets().width(), GetInsets().height());
  return size;
}

gfx::Size Label::GetMaximumSize() const {
  return GetPreferredSize({});
}

int Label::GetLabelHeightForWidth(int w) const {
  if (!GetVisible() && collapse_when_hidden_) {
    return 0;
  }

  w -= GetInsets().width();
  int height = 0;
  int base_line_height = GetLineHeight();
  if (!GetMultiLine() || GetText().empty() || w < 0) {
    height = base_line_height;
  } else if (w == 0) {
    height =
        std::max(base::checked_cast<int>(GetMaxLines()), 1) * base_line_height;
  } else {
    // SetDisplayRect() has a side effect for later calls of GetStringSize().
    // Be careful to invoke full_text_->SetDisplayRect(gfx::Rect()) to
    // cancel this effect before the next time GetStringSize() is called.
    // It's beneficial not to cancel here, considering that some layout managers
    // invoke GetHeightForWidth() for the same width multiple times and
    // |full_text_| can cache the height.
    full_text_->SetDisplayRect(gfx::Rect(0, 0, w, 0));
    int string_height = full_text_->GetStringSize().height();
    // Cap the number of lines to GetMaxLines() if that's set.
    height = GetMaxLines() > 0
                 ? std::min(base::checked_cast<int>(GetMaxLines()) *
                                base_line_height,
                            string_height)
                 : string_height;
  }
  height -= gfx::ShadowValue::GetMargin(full_text_->shadows()).height();
  return height + GetInsets().height();
}

View* Label::GetTooltipHandlerForPoint(const gfx::Point& point) {
  if (!handles_tooltips_ ||
      (GetTooltipText().empty() && !ShouldShowDefaultTooltip())) {
    return nullptr;
  }

  return HitTestPoint(point) ? this : nullptr;
}

bool Label::GetCanProcessEventsWithinSubtree() const {
  return !!GetRenderTextForSelectionController();
}

WordLookupClient* Label::GetWordLookupClient() {
  return this;
}

std::unique_ptr<gfx::RenderText> Label::CreateRenderText() const {
  // Multi-line labels only support NO_ELIDE and ELIDE_TAIL for now.
  // TODO(warx): Investigate more elide text support.
  gfx::ElideBehavior elide_behavior =
      GetMultiLine() && (elide_behavior_ != gfx::NO_ELIDE) ? gfx::ELIDE_TAIL
                                                           : elide_behavior_;

  std::unique_ptr<gfx::RenderText> render_text =
      full_text_->CreateInstanceOfSameStyle(GetText());
  render_text->SetHorizontalAlignment(GetHorizontalAlignment());
  render_text->SetVerticalAlignment(GetVerticalAlignment());
  render_text->SetElideBehavior(elide_behavior);
  render_text->SetObscured(GetObscured());
  render_text->SetMinLineHeight(GetLineHeight());
  render_text->set_shadows(GetShadows());
  const bool multiline = GetMultiLine();
  render_text->SetMultiline(multiline);
  render_text->SetMaxLines(multiline ? GetMaxLines() : size_t{0});
  render_text->SetWordWrapBehavior(full_text_->word_wrap_behavior());
  if (mnemonic_mode_ == MnemonicMode::kUnderline && mnemonic_range_.IsValid()) {
    render_text->ApplyStyle(gfx::TEXT_STYLE_UNDERLINE, true, mnemonic_range_);
  }

  // Setup render text for selection controller.
  if (GetSelectable()) {
    render_text->set_focused(HasFocus());
    if (stored_selection_range_.IsValid()) {
      render_text->SelectRange(stored_selection_range_);
    }
  }

  return render_text;
}

gfx::Rect Label::GetTextBounds() const {
  MaybeBuildDisplayText();

  if (!display_text_) {
    return gfx::Rect(GetTextSize());
  }

  return gfx::Rect(gfx::Point() + display_text_->GetLineOffset(0),
                   display_text_->GetStringSize());
}

int Label::GetFontListY() const {
  MaybeBuildDisplayText();

  if (!display_text_) {
    return 0;
  }

  return GetInsets().top() + display_text_->GetBaseline() -
         font_list().GetBaseline();
}

void Label::PaintText(gfx::Canvas* canvas) {
  MaybeBuildDisplayText();

  if (display_text_) {
    display_text_->Draw(canvas);
  }

#if !BUILDFLAG(IS_CHROMEOS)
  // TODO(crbug.com/40725997): Enable this DCHECK on ChromeOS by fixing either
  // this check (to correctly idenfify more paints-on-opaque cases), refactoring
  // parents to use background() or by fixing subpixel-rendering issues that the
  // DCHECK detects.
  if (!display_text_ || display_text_->subpixel_rendering_suppressed() ||
      skip_subpixel_rendering_opacity_check_) {
    return;
  }

  // Ensure that, if we're using subpixel rendering, we're painted to an opaque
  // region. Subpixel rendering will sample from the r,g,b color channels of the
  // canvas. These values are incorrect when sampling from transparent pixels.
  // Note that these checks may need to be amended for other methods of painting
  // opaquely underneath the Label. For now, individual cases can skip this
  // DCHECK by calling Label::SetSkipSubpixelRenderingOpacityCheck().
  for (View* view = this; view; view = view->parent()) {
    // This is our approximation of being painted on an opaque region. If any
    // parent has an opaque background we assume that that background covers the
    // text bounds. This is not necessarily true as the background could be
    // inset from the parent bounds, and color() does not imply that all of
    // the background is painted with the same opaque color.
    const auto* background = view->background();
    auto* color_provider = view->GetColorProvider();
    if (background && color_provider &&
        IsOpaque(background->color().ResolveToSkColor(color_provider))) {
      break;
    }

    if (view->layer()) {
      // If we aren't painted to an opaque background, we must paint to an
      // opaque layer.
      // TODO(crbug.com/583905992): CHECK-exclusion: Convert to a CHECK once we
      // are confident it won't be triggered.
      DCHECK(view->layer()->fills_bounds_opaquely());
      break;
    }
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

void Label::OnBoundsChanged(const gfx::Rect& previous_bounds) {
  if (display_text_) {
    gfx::Rect rect = GetContentsBounds();
    if (rect.IsEmpty()) {
      ClearDisplayText();
    } else {
      rect.Inset(-gfx::ShadowValue::GetMargin(GetShadows()));
      if (rect != display_text_->display_rect()) {
        display_text_->SetDisplayRect(rect);
        SchedulePaint();
      }
    }
  }

  UpdateTooltipText();
#if BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)
  MaybeRefreshAccessibleTextOffsets();
#endif  // BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)
  OnDisplayTextTruncation();
}

void Label::OnPaint(gfx::Canvas* canvas) {
  View::OnPaint(canvas);
  PaintText(canvas);
}

void Label::OnThemeChanged() {
  View::OnThemeChanged();
  UpdateColorsFromTheme();
}

ui::Cursor Label::GetCursor(const ui::MouseEvent& event) {
  return GetRenderTextForSelectionController() ? ui::mojom::CursorType::kIBeam
                                               : ui::Cursor();
}

void Label::OnFocus() {
  gfx::RenderText* render_text = GetRenderTextForSelectionController();
  if (render_text) {
    render_text->set_focused(true);
    SchedulePaint();
  }
  View::OnFocus();
}

void Label::OnBlur() {
  gfx::RenderText* render_text = GetRenderTextForSelectionController();
  if (render_text) {
    render_text->set_focused(false);
    SchedulePaint();
  }
  View::OnBlur();
}

bool Label::OnMousePressed(const ui::MouseEvent& event) {
  if (!GetRenderTextForSelectionController()) {
    return false;
  }

  const bool had_focus = HasFocus();

  // RequestFocus() won't work when the label has FocusBehavior::NEVER. Hence
  // explicitly set the focused view.
  // TODO(karandeepb): If a widget with a label having FocusBehavior::NEVER as
  // the currently focused view (due to selection) was to lose focus, focus
  // won't be restored to the label (and hence a text selection won't be drawn)
  // when the widget gets focus again. Fix this.
  // Tracked in https://crbug.com/630365.
  if ((event.IsOnlyLeftMouseButton() || event.IsOnlyRightMouseButton()) &&
      GetFocusManager() && !had_focus) {
    GetFocusManager()->SetFocusedView(this);
  }

  if (ui::Clipboard::IsSupportedClipboardBuffer(
          ui::ClipboardBuffer::kSelection)) {
    if (event.IsOnlyMiddleMouseButton() && GetFocusManager() && !had_focus) {
      GetFocusManager()->SetFocusedView(this);
    }
  }

  return selection_controller_->OnMousePressed(
      event, false,
      had_focus
          ? SelectionController::InitialFocusStateOnMousePress::kFocused
          : SelectionController::InitialFocusStateOnMousePress::kUnFocused);
}

bool Label::OnMouseDragged(const ui::MouseEvent& event) {
  if (!GetRenderTextForSelectionController()) {
    return false;
  }

  return selection_controller_->OnMouseDragged(event);
}

void Label::OnMouseReleased(const ui::MouseEvent& event) {
  if (!GetRenderTextForSelectionController()) {
    return;
  }

  selection_controller_->OnMouseReleased(event);
}

void Label::OnMouseCaptureLost() {
  if (!GetRenderTextForSelectionController()) {
    return;
  }

  selection_controller_->OnMouseCaptureLost();
}

bool Label::OnKeyPressed(const ui::KeyEvent& event) {
  if (!GetRenderTextForSelectionController()) {
    return false;
  }

  const bool shift = event.IsShiftDown();
  const bool control = event.IsControlDown();
  const bool alt = event.IsAltDown() || event.IsAltGrDown();

  switch (event.key_code()) {
    case ui::VKEY_C:
      if (control && !alt && HasSelection()) {
        CopyToClipboard();
        return true;
      }
      break;
    case ui::VKEY_INSERT:
      if (control && !shift && HasSelection()) {
        CopyToClipboard();
        return true;
      }
      break;
    case ui::VKEY_A:
      if (control && !alt && !GetText().empty()) {
        SelectAll();
        CHECK(HasSelection(), base::NotFatalUntil::M163);
        UpdateSelectionClipboard();
        return true;
      }
      break;
    default:
      break;
  }

  return false;
}

bool Label::AcceleratorPressed(const ui::Accelerator& accelerator) {
  // Allow the "Copy" action from the Chrome menu to be invoked. E.g., if a user
  // selects a Label on a web modal dialog. "Select All" doesn't appear in the
  // Chrome menu so isn't handled here. The Label does not register this
  // accelerator with the FocusManager: BrowserView::CutCopyPaste() calls this
  // on the focused view directly, and the Ctrl+C key itself is handled in
  // OnKeyPressed().
  if (accelerator.key_code() == ui::VKEY_C && accelerator.IsCtrlDown()) {
    CopyToClipboard();
    return true;
  }
  return false;
}

bool Label::CanHandleAccelerators() const {
  // Focus needs to be checked since the accelerator for the Copy command from
  // the Chrome menu should only be handled when the current view has focus. See
  // related comment in BrowserView::CutCopyPaste.
  return HasFocus() && GetRenderTextForSelectionController() &&
         View::CanHandleAccelerators();
}

void Label::SetBorder(std::unique_ptr<Border> b) {
  const gfx::Rect old_contents_bounds = GetContentsBounds();
  View::SetBorder(std::move(b));
  const gfx::Rect new_contents_bounds = GetContentsBounds();
  if (new_contents_bounds == old_contents_bounds ||
      (new_contents_bounds.IsEmpty() && old_contents_bounds.IsEmpty())) {
    return;
  }

  if (display_text_) {
    if (new_contents_bounds.IsEmpty()) {
      ClearDisplayText();
    } else {
      gfx::Rect rect = new_contents_bounds;
      // Match MaybeBuildDisplayText(), which reserves space for the label's
      // configured text shadows before laying out the painted text.
      rect.Inset(-gfx::ShadowValue::GetMargin(GetShadows()));
      display_text_->SetDisplayRect(rect);
    }
  }

  UpdateTooltipText();
  OnDisplayTextTruncation();
}

#if BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)
void Label::OnAccessibilityInitializing(ui::AXNodeData* data) {
  if (display_text_ && ::ui::AXPlatform::GetInstance().IsUiaProviderEnabled()) {
    ax_name_used_to_compute_offsets_ = GetViewAccessibility().GetCachedName();

    data->AddIntListAttribute(ax::mojom::IntListAttribute::kCharacterOffsets,
                              ComputeTextOffsets(display_text_.get()));

    if (!GetObscured()) {
      WordBoundaries boundaries = ComputeWordBoundaries(GetText());
      data->AddIntListAttribute(ax::mojom::IntListAttribute::kWordStarts,
                                boundaries.starts);
      data->AddIntListAttribute(ax::mojom::IntListAttribute::kWordEnds,
                                boundaries.ends);
    }
  }
}

void Label::MaybeRefreshAccessibleTextOffsets() const {
  if (::ui::AXPlatform::GetInstance().IsUiaProviderEnabled() &&
      GetViewAccessibility().is_initialized() &&
      ax_name_used_to_compute_offsets_ !=
          GetViewAccessibility().GetCachedName()) {
    GetViewAccessibility().ClearTextOffsets();
    ax_name_used_to_compute_offsets_.clear();

    if (RefreshAccessibleTextOffsetsIfNeeded()) {
      ax_name_used_to_compute_offsets_ = GetViewAccessibility().GetCachedName();
    }
  }
}

bool Label::RefreshAccessibleTextOffsetsIfNeeded() const {
  // TODO(https://crbug.com/325137417): Should we clear the display text after
  // we rebuilt it only for accessibility purposes? Investigate this once we
  // migrate the text offsets attributes.
  MaybeBuildDisplayText();
  // TODO(crbug.com/40933356): Add support for multiline textfields.
  if (!display_text_ || display_text_->multiline()) {
    return false;
  }

  GetViewAccessibility().SetCharacterOffsets(
      ComputeTextOffsets(display_text_.get()));

  if (!GetObscured()) {
    WordBoundaries boundaries = ComputeWordBoundaries(GetText());
    GetViewAccessibility().SetWordStarts(boundaries.starts);
    GetViewAccessibility().SetWordEnds(boundaries.ends);
  }

  return true;
}
#endif  // BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)

void Label::OnDeviceScaleFactorChanged(float old_device_scale_factor,
                                       float new_device_scale_factor) {
  View::OnDeviceScaleFactorChanged(old_device_scale_factor,
                                   new_device_scale_factor);
  // When the device scale factor is changed, some font rendering parameters is
  // changed (especially, hinting). The bounding box of the text has to be
  // re-computed based on the new parameters. See crbug.com/441439
  PreferredSizeChanged();
}

void Label::VisibilityChanged(View* starting_from, bool is_visible) {
  if (!is_visible) {
    ClearDisplayText();
  }
}

void Label::ShowContextMenuForViewImpl(View* source,
                                       const gfx::Point& point,
                                       ui::mojom::MenuSourceType source_type) {
  if (!GetRenderTextForSelectionController()) {
    return;
  }

  context_menu_runner_ = std::make_unique<MenuRunner>(
      &context_menu_contents_,
      MenuRunner::HAS_MNEMONICS | MenuRunner::CONTEXT_MENU);
  context_menu_runner_->RunMenuAt(GetWidget(), nullptr,
                                  gfx::Rect(point, gfx::Size()),
                                  MenuAnchorPosition::kTopLeft, source_type);
}

bool Label::GetWordLookupDataAtPoint(const gfx::Point& point,
                                     gfx::DecoratedText* decorated_word,
                                     gfx::Rect* rect) {
  gfx::RenderText* render_text = GetRenderTextForSelectionController();
  if (render_text && !render_text->obscured()) {
    return render_text->GetWordLookupDataAtPoint(point, decorated_word, rect);
  }
  return false;
}

bool Label::GetWordLookupDataFromSelection(gfx::DecoratedText* decorated_text,
                                           gfx::Rect* rect) {
  gfx::RenderText* render_text = GetRenderTextForSelectionController();
  return render_text ? render_text->GetLookupDataForRange(
                           render_text->selection(), decorated_text, rect)
                     : false;
}

gfx::RenderText* Label::GetRenderTextForSelectionController() {
  return const_cast<gfx::RenderText*>(
      static_cast<const Label*>(this)->GetRenderTextForSelectionController());
}

bool Label::IsReadOnly() const {
  return true;
}

bool Label::SupportsDrag() const {
  // TODO(crbug.com/40491606): Labels should support dragging selected text.
  return false;
}

bool Label::HasTextBeingDragged() const {
  return false;
}

void Label::SetTextBeingDragged(bool value) {
  NOTREACHED();
}

int Label::GetViewHeight() const {
  return height();
}

int Label::GetViewWidth() const {
  return width();
}

int Label::GetDragSelectionDelay() const {
  // Labels don't need to use a repeating timer to update the drag selection.
  // Since the cursor is disabled for labels, a selection outside the display
  // area won't change the text in the display area. It is expected that all the
  // text will fit in the display area for labels anyway.
  return 0;
}

void Label::OnBeforePointerAction() {}

void Label::OnAfterPointerAction(bool text_changed, bool selection_changed) {
  CHECK(!text_changed, base::NotFatalUntil::M163);
  if (selection_changed) {
    SchedulePaint();
  }
}

void Label::PasteSelectionClipboard(base::OnceCallback<void(bool)> callback) {
  NOTREACHED();
}

void Label::UpdateSelectionClipboard() {
  if (ui::Clipboard::IsSupportedClipboardBuffer(
          ui::ClipboardBuffer::kSelection)) {
    if (!GetObscured()) {
      ui::ScopedClipboardWriter(ui::ClipboardBuffer::kSelection)
          .WriteText(GetSelectedText());
    }
  }
}

bool Label::IsCommandIdChecked(int command_id) const {
  return true;
}

bool Label::IsCommandIdEnabled(int command_id) const {
  switch (command_id) {
    case MenuCommands::kCopy:
      return HasSelection() && !GetObscured();
    case MenuCommands::kSelectAll:
      return GetRenderTextForSelectionController() && !GetText().empty();
  }
  return false;
}

void Label::ExecuteCommand(int command_id, int event_flags) {
  switch (command_id) {
    case MenuCommands::kCopy:
      CopyToClipboard();
      break;
    case MenuCommands::kSelectAll:
      SelectAll();
      CHECK(HasSelection(), base::NotFatalUntil::M163);
      UpdateSelectionClipboard();
      break;
    default:
      NOTREACHED();
  }
}

void Label::AddDisplayTextTruncationCallback(
    base::RepeatingCallback<void(Label*)> callback) {
  on_display_text_truncation_changed_callback_ = callback;
}

void Label::AddLabelTooltipTextChangedCallback(
    base::RepeatingCallback<void()> callback) {
  label_tooltip_text_changed_callback_ = std::move(callback);
}

bool Label::GetAcceleratorForCommandId(int command_id,
                                       ui::Accelerator* accelerator) const {
  switch (command_id) {
    case MenuCommands::kCopy:
      *accelerator = ui::Accelerator(ui::VKEY_C, ui::EF_CONTROL_DOWN);
      return true;

    case MenuCommands::kSelectAll:
      *accelerator = ui::Accelerator(ui::VKEY_A, ui::EF_CONTROL_DOWN);
      return true;

    default:
      return false;
  }
}

const gfx::RenderText* Label::GetRenderTextForSelectionController() const {
  if (!GetSelectable()) {
    return nullptr;
  }
  MaybeBuildDisplayText();

  // This may be null when the content bounds of the view are empty.
  return display_text_.get();
}

void Label::Init(std::u16string_view text,
                 const gfx::FontList& font_list,
                 gfx::DirectionalityMode directionality_mode) {
  full_text_ = gfx::RenderText::CreateRenderText();
  full_text_->SetHorizontalAlignment(gfx::ALIGN_CENTER);
  full_text_->SetFontList(font_list);
  full_text_->SetCursorEnabled(false);
  full_text_->SetWordWrapBehavior(gfx::TRUNCATE_LONG_WORDS);
  full_text_->SetMinLineHeight(GetLineHeight());
  UpdateFullTextElideBehavior();
  full_text_->SetDirectionalityMode(directionality_mode);

  GetViewAccessibility().SetRole(text_context_ == style::CONTEXT_DIALOG_TITLE
                                     ? ax::mojom::Role::kTitleBar
                                     : ax::mojom::Role::kStaticText);
  GetViewAccessibility().SetName(std::u16string(text));

  SetText(text);

  // Only selectable labels will get requests to show the context menu, due to
  // GetCanProcessEventsWithinSubtree().
  BuildContextMenuContents();
  set_context_menu_controller(this);
  GetViewAccessibility().set_needs_ax_tree_manager(true);

  if (!base::FeatureList::IsEnabled(features::kLabelDefaultTooltipFastPath)) {
    // Redundant: SetText() above already updated the tooltip if `text` is
    // non-empty. Otherwise, the tooltip is already empty, as it should be.
    UpdateTooltipText();
  }
}

void Label::MaybeBuildDisplayText() const {
  if (display_text_) {
    return;
  }

  gfx::Rect rect = GetContentsBounds();
  if (rect.IsEmpty()) {
    return;
  }

  rect.Inset(-gfx::ShadowValue::GetMargin(GetShadows()));
  display_text_ = CreateRenderText();
  display_text_->SetDisplayRect(rect);
  stored_selection_range_ = gfx::Range::InvalidRange();
  ApplyTextColors();
}

gfx::Size Label::GetTextSize() const {
  return GetBoundedTextSize({width(), {}});
}

gfx::Size Label::GetBoundedTextSize(const SizeBounds& available_size) const {
  gfx::Size size;
  const int base_line_height = GetLineHeight();
  SizeBound w =
      std::max<SizeBound>(0, available_size.width() - GetInsets().width());
  if (GetText().empty() || (w == 0 && GetMultiLine())) {
    size = gfx::Size(0, base_line_height);
  } else if (max_width_single_line_ > 0) {
    CHECK(!GetMultiLine(), base::NotFatalUntil::M163);
    // Enable eliding during text width calculation. This allows the RenderText
    // to report an accurate width given the constraints and how it determines
    // to elide the text. If we simply clamp the width to the max after the
    // fact, then there may be some empty space left over *after* an ellipsis.
    // TODO(kerenzhu): `available_size` should be respected, but doing so will
    // break tests. Fix that.
    full_text_->SetDisplayRect(
        gfx::Rect(0, 0, max_width_single_line_ - GetInsets().width(), 0));
    size = full_text_->GetStringSize();

    if (base_line_height > 0) {
      size.set_height(base::checked_cast<int>(GetRequiredLines()) *
                      base_line_height);
    }
  } else {
    const int width = w.is_bounded() ? w.value() : 0;
    // SetDisplayRect() has side-effect. The text height will change to respect
    // width.
    // TODO(crbug.com/400028865): full_text_'s eliding behavior should align
    // with the label. Currently, it always returns non-elided width,
    // effectively preventing the label to shrink. It should be as small as the
    // width of "...". This issue currently causes overflow in a horizontal
    // layout that has multiple single-line labels.
    full_text_->SetDisplayRect(gfx::Rect(0, 0, width, 0));
    size = full_text_->GetStringSize();

    if (base_line_height > 0) {
      const int min_total_height =
          base::checked_cast<int>(GetRequiredLines()) * base_line_height;
      size.set_height(std::max(size.height(), min_total_height));
    }
  }

  const gfx::Insets shadow_margin = -gfx::ShadowValue::GetMargin(GetShadows());
  size.Enlarge(shadow_margin.width(), shadow_margin.height());
  return size;
}

SkColor Label::GetForegroundColor(SkColor foreground,
                                  SkColor background) const {
  return (auto_color_readability_enabled_ && IsOpaque(background))
             ? color_utils::BlendForMinContrast(foreground, background).color
             : foreground;
}

void Label::RecalculateColors() {
  SkColor enabled_color = gfx::kPlaceholderColor;
  if (resolved_enabled_color_) {
    enabled_color = resolved_enabled_color_.value();
  } else if (requested_enabled_color_ &&
             requested_enabled_color_->IsPhysical()) {
    enabled_color =
        requested_enabled_color_->ResolveToSkColor(/*color_provider=*/nullptr);
  }

  SkColor background_color = gfx::kPlaceholderColor;
  if (resolved_background_color_) {
    background_color = resolved_background_color_.value();
  } else if (requested_background_color_ &&
             requested_background_color_->IsPhysical()) {
    background_color = requested_background_color_->ResolveToSkColor(
        /*color_provider=*/nullptr);
  }

  actual_enabled_color_ = GetForegroundColor(enabled_color, background_color);
  actual_background_color_ = background_color;

  // Using GetResultingPaintColor() here allows non-opaque selection backgrounds
  // to still participate in auto color readability, assuming
  // |background_color_| is itself opaque.
  actual_selection_text_color_ = GetForegroundColor(
      requested_selection_text_color_,
      color_utils::GetResultingPaintColor(selection_background_color_,
                                          GetBackgroundColor()));

  ApplyTextColors();
  SchedulePaint();
}

void Label::ApplyTextColors() const {
  if (!display_text_) {
    return;
  }

  display_text_->SetColor(GetEnabledColor());
  display_text_->set_selection_color(actual_selection_text_color_);
  display_text_->set_selection_background_focused_color(
      selection_background_color_);

  const bool subpixel_rendering_enabled =
      subpixel_rendering_enabled_ && IsOpaque(GetBackgroundColor());
  display_text_->set_subpixel_rendering_suppressed(!subpixel_rendering_enabled);
}

void Label::UpdateColorsFromTheme() {
  ui::ColorProvider* color_provider = GetColorProvider();

  if (requested_enabled_color_) {
    resolved_enabled_color_ =
        requested_enabled_color_->ResolveToSkColor(color_provider);
  } else {
    const std::optional<SkColor> cascading_color =
        GetCascadingProperty(this, kCascadingLabelEnabledColor);
    resolved_enabled_color_ =
        cascading_color.value_or(GetColorProvider()->GetColor(
            TypographyProvider::Get().GetColorId(text_context_, text_style_)));
  }

  if (requested_background_color_) {
    resolved_background_color_ =
        requested_background_color_->ResolveToSkColor(color_provider);
  } else {
    resolved_background_color_ =
        color_provider->GetColor(ui::kColorDialogBackground);
  }

  if (!selection_text_color_set_) {
    requested_selection_text_color_ =
        color_provider->GetColor(ui::kColorLabelSelectionForeground);
  }
  if (!selection_background_color_set_) {
    selection_background_color_ =
        color_provider->GetColor(ui::kColorLabelSelectionBackground);
  }
  RecalculateColors();
}

bool Label::ShouldShowDefaultTooltip() const {
  if (base::FeatureList::IsEnabled(features::kLabelDefaultTooltipFastPath)) {
    // Avoid computing the text size, which requires shaping, when the answer is
    // known without it.
    if (GetObscured() || GetText().empty()) {
      return false;
    }
    if (GetContentsBounds().width() == 0) {
      // No text fits in zero width (e.g. the label isn't laid out yet).
      return true;
    }
  }

  const gfx::Size text_size = GetTextSize();
  const gfx::Size size = GetContentsBounds().size();
  return !GetObscured() &&
         (text_size.width() > size.width() ||
          (GetMultiLine() && text_size.height() > size.height()));
}

void Label::ClearDisplayText() {
  // The HasSelection() call below will build |display_text_| in case it is
  // empty. Return early to avoid this.
  if (!display_text_) {
    return;
  }

  // Persist the selection range if there is an active selection.
  if (HasSelection()) {
    stored_selection_range_ =
        GetRenderTextForSelectionController()->selection();
  }
  display_text_ = nullptr;

  SchedulePaint();
}

std::u16string_view Label::GetSelectedText() const {
  const gfx::RenderText* render_text = GetRenderTextForSelectionController();
  return render_text ? render_text->GetTextFromRange(render_text->selection())
                     : std::u16string_view();
}

void Label::CopyToClipboard() {
  if (!HasSelection() || GetObscured()) {
    return;
  }
  ui::ScopedClipboardWriter(ui::ClipboardBuffer::kCopyPaste)
      .WriteText(GetSelectedText());
}

void Label::BuildContextMenuContents() {
  context_menu_contents_.AddItemWithStringId(MenuCommands::kCopy, IDS_APP_COPY);
  context_menu_contents_.AddItemWithStringId(MenuCommands::kSelectAll,
                                             IDS_APP_SELECT_ALL);
}

void Label::UpdateFullTextElideBehavior() {
  // In single line mode when a max width has been set, |full_text_| uses
  // elision to properly calculate the text size. Otherwise, it is not elided.
  full_text_->SetElideBehavior(max_width_single_line_ > 0 ? elide_behavior_
                                                          : gfx::NO_ELIDE);
}

void Label::OnDisplayTextTruncation() {
  if (on_display_text_truncation_changed_callback_) {
    on_display_text_truncation_changed_callback_.Run(this);
  }
}

BEGIN_METADATA(Label)
ADD_PROPERTY_METADATA(std::u16string, Text)
ADD_PROPERTY_METADATA(Label::MnemonicMode, MnemonicMode)
ADD_PROPERTY_METADATA(int, TextContext)
ADD_PROPERTY_METADATA(int, TextStyle)
ADD_PROPERTY_METADATA(bool, AutoColorReadabilityEnabled)
ADD_PROPERTY_METADATA(SkColor, EnabledColor, ui::metadata::SkColorConverter)
ADD_PROPERTY_METADATA(gfx::ElideBehavior, ElideBehavior)
ADD_PROPERTY_METADATA(SkColor, BackgroundColor, ui::metadata::SkColorConverter)
ADD_PROPERTY_METADATA(SkColor,
                      SelectionTextColor,
                      ui::metadata::SkColorConverter)
ADD_PROPERTY_METADATA(SkColor,
                      SelectionBackgroundColor,
                      ui::metadata::SkColorConverter)
ADD_PROPERTY_METADATA(bool, SubpixelRenderingEnabled)
ADD_PROPERTY_METADATA(bool, SkipSubpixelRenderingOpacityCheck)
ADD_PROPERTY_METADATA(gfx::ShadowValues, Shadows)
ADD_PROPERTY_METADATA(gfx::HorizontalAlignment, HorizontalAlignment)
ADD_PROPERTY_METADATA(gfx::VerticalAlignment, VerticalAlignment)
ADD_PROPERTY_METADATA(int, LineHeight)
ADD_PROPERTY_METADATA(bool, MultiLine)
ADD_PROPERTY_METADATA(size_t, MaxLines)
ADD_PROPERTY_METADATA(bool, Obscured)
ADD_PROPERTY_METADATA(bool, AllowCharacterBreak)
ADD_PROPERTY_METADATA(bool, HandlesTooltips)
ADD_PROPERTY_METADATA(bool, CollapseWhenHidden)
ADD_PROPERTY_METADATA(int, MaximumWidth)
END_METADATA

}  // namespace views

DEFINE_ENUM_CONVERTERS(views::Label::MnemonicMode,
                       {views::Label::MnemonicMode::kNone, u"kNone"},
                       {views::Label::MnemonicMode::kHide, u"kHide"},
                       {views::Label::MnemonicMode::kUnderline, u"kUnderline"})
