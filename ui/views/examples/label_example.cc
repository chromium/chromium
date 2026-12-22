// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/label_example.h"

#include <memory>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/gfx/text_constants.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/combobox/combobox.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/examples/example_combobox_model.h"
#include "ui/views/examples/example_layout.h"
#include "ui/views/examples/examples_color_id.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/layout/table_layout.h"
#include "ui/views/layout/table_layout_view.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view.h"

namespace views::examples {

namespace {

constexpr auto kAlignments =
    std::to_array<const char* const>({"Left", "Center", "Right", "Head"});

// A Label with a clamped preferred width to demonstrate eliding or wrapping.
class ExamplePreferredSizeLabel : public Label {
  METADATA_HEADER(ExamplePreferredSizeLabel, Label)

 public:
  ExamplePreferredSizeLabel() {
    SetBorder(CreateSolidBorder(1, ExamplesColorIds::kColorLabelExampleBorder));
  }

  ExamplePreferredSizeLabel(const ExamplePreferredSizeLabel&) = delete;
  ExamplePreferredSizeLabel& operator=(const ExamplePreferredSizeLabel&) =
      delete;

  ~ExamplePreferredSizeLabel() override = default;

  // Label:
  gfx::Size CalculatePreferredSize(
      const SizeBounds& available_size) const override {
    return gfx::Size(50,
                     Label::CalculatePreferredSize(available_size).height());
  }
};

BEGIN_METADATA(ExamplePreferredSizeLabel)
END_METADATA

// static
constexpr auto kElideBehaviors = std::to_array<const char* const>(
    {"No Elide", "Truncate", "Elide Head", "Elide Middle", "Elide Tail",
     "Elide Email", "Fade Tail"});

}  // namespace

LabelExample::LabelExample() = default;

LabelExample::~LabelExample() {
  if (textfield_) {
    textfield_->set_controller(nullptr);
  }
  observer_.Reset();
}

void LabelExample::CreateExampleView(View* container) {
  observer_.Observe(container);

  constexpr char16_t kHelloWorldHebrew[] =
      u"\x5e9\x5dc\x5d5\x5dd \x5d4\x5e2\x5d5\x5dc\x5dd!";
  constexpr char16_t kCustomLabelText[] =
      u"Use the provided controls to configure the content and presentation of "
      u"this custom label.";

  auto combobox =
      [this](const std::u16string& name, base::span<const char* const> items,
             void (LabelExample::*function)(), raw_ptr<Combobox>* address) {
        return Builder<Combobox>()
            .CopyAddressTo(address)
            .SetOwnedModel(std::make_unique<ExampleComboboxModel>(items))
            .SetSelectedIndex(0)
            .SetAccessibleName(name)
            .SetCallback(base::BindRepeating(function, base::Unretained(this)));
      };
  auto checkbox = [this](const std::u16string& text,
                         void (LabelExample::*function)(),
                         raw_ptr<Checkbox>* address) {
    return Builder<Checkbox>().CopyAddressTo(address).SetText(text).SetCallback(
        base::BindRepeating(function, base::Unretained(this)));
  };

  // A customizable label and various controls to modify its presentation.
  Label* content_label = nullptr;
  Builder<BoxLayoutView> custom_label_controls =
      Builder<BoxLayoutView>()
          .SetOrientation(BoxLayout::Orientation::kVertical)
          .SetBorder(CreateSolidBorder(
              2, ExamplesColorIds::kColorLabelExampleCustomBorder))
          .SetBackground(CreateSolidBackground(
              ExamplesColorIds::kColorLabelExampleCustomBackground))
          .AddChildren(
              Builder<TableLayoutView>()
                  .AddColumn(LayoutAlignment::kStart, LayoutAlignment::kStretch,
                             TableLayout::kFixedSize,
                             TableLayout::ColumnSize::kUsePreferred, 0, 0)
                  .AddColumn(LayoutAlignment::kStretch,
                             LayoutAlignment::kStretch, 1.0f,
                             TableLayout::ColumnSize::kUsePreferred, 0, 0)
                  .AddRows(3, TableLayout::kFixedSize, 0)
                  .AddChildren(
                      Builder<Label>()
                          .CopyAddressTo(&content_label)
                          .SetText(u"Content: "),
                      Builder<Textfield>()
                          .CopyAddressTo(&textfield_)
                          .SetText(kCustomLabelText)
                          .SetController(this)
                          .SetSelectedRange(gfx::Range()),
                      Builder<Label>().SetText(u"Alignment: "),
                      combobox(u"Alignment: ", kAlignments,
                               &LabelExample::AlignmentChanged, &alignment_),
                      Builder<Label>().SetText(u"Elide Behavior: "),
                      combobox(u"Elide Behavior: ", kElideBehaviors,
                               &LabelExample::ElidingChanged,
                               &elide_behavior_)),
              Builder<BoxLayoutView>().AddChildren(
                  checkbox(u"Multiline",
                           &LabelExample::MultilineCheckboxPressed,
                           &multiline_),
                  checkbox(u"Shadows", &LabelExample::ShadowsCheckboxPressed,
                           &shadows_),
                  checkbox(u"Selectable",
                           &LabelExample::SelectableCheckboxPressed,
                           &selectable_)),
              Builder<View>().SetPreferredSize(gfx::Size(1, 8)),
              Builder<Label>(std::make_unique<ExamplePreferredSizeLabel>())
                  .CopyAddressTo(&custom_label_)
                  .SetHorizontalAlignment(gfx::ALIGN_LEFT)
                  .SetElideBehavior(gfx::NO_ELIDE)
                  .SetText(kCustomLabelText));

  // A very simple label example, followed by additional helpful examples.
  Builder<View>(container)
      .AddChild(
          CreateFillingExampleLayout().SetBetweenChildSpacing(10).AddChildren(
              Builder<Label>().SetText(u"Hello world!"),
              Builder<Label>()
                  .SetText(kHelloWorldHebrew)
                  .SetHorizontalAlignment(gfx::ALIGN_RIGHT),
              Builder<Label>()
                  .SetText(u"A UTF16 surrogate pair: \x5d0\x5b0")
                  .SetHorizontalAlignment(gfx::ALIGN_RIGHT),
              Builder<Label>()
                  .SetText(u"A left-aligned blue label.")
                  .SetHorizontalAlignment(gfx::ALIGN_LEFT)
                  .SetEnabledColor(
                      ExamplesColorIds::kColorLabelExampleBlueLabel),
              Builder<Label>().SetText(u"Password!").SetObscured(true),
              Builder<Label>()
                  .CopyAddressTo(&label_)
                  .SetText(u"A Courier-18 label with shadows.")
                  .SetFontList(gfx::FontList("Courier, 18px")),
              Builder<Label>(std::make_unique<ExamplePreferredSizeLabel>())
                  .SetText(u"A long label will elide toward its logical end "
                           u"if the text's width exceeds the label's "
                           u"available width."),
              Builder<Label>(std::make_unique<ExamplePreferredSizeLabel>())
                  .SetText(u"A multi-line label will wrap onto subsequent "
                           u"lines if the text's width exceeds the label's "
                           u"available width, which is helpful for extemely "
                           u"long text used to demonstrate line wrapping.")
                  .SetMultiLine(true),
              Builder<Label>()
                  .SetText(u"Label with thick border")
                  .SetBorder(CreateSolidBorder(
                      20, ExamplesColorIds::kColorLabelExampleThickBorder)),
              Builder<Label>()
                  .SetText(u"A multiline label...\n\n...which supports text "
                           u"selection")
                  .SetSelectable(true)
                  .SetMultiLine(true),
              std::move(custom_label_controls)))
      .BuildChildren();

  textfield_->GetViewAccessibility().SetName(*content_label);
  // Disable the text selection checkbox if |custom_label_| does not support
  // text selection.
  selectable_->SetEnabled(custom_label_->IsSelectionSupported());
}

void LabelExample::MultilineCheckboxPressed() {
  custom_label_->SetMultiLine(multiline_->GetChecked());
}

void LabelExample::ShadowsCheckboxPressed() {
  gfx::ShadowValues shadows;
  if (shadows_->GetChecked()) {
    auto* const cp = custom_label_->GetColorProvider();
    shadows = {
        gfx::ShadowValue(
            gfx::Vector2d(), 1,
            cp->GetColor(ExamplesColorIds::kColorLabelExampleUpperShadow)),
        gfx::ShadowValue(
            gfx::Vector2d(2, 2), 0,
            cp->GetColor(ExamplesColorIds::kColorLabelExampleLowerShadow))};
  }
  custom_label_->SetShadows(shadows);
}

void LabelExample::SelectableCheckboxPressed() {
  custom_label_->SetSelectable(selectable_->GetChecked());
}

void LabelExample::ContentsChanged(Textfield* sender,
                                   const std::u16string& new_contents) {
  custom_label_->SetText(new_contents);
}

void LabelExample::AlignmentChanged() {
  custom_label_->SetHorizontalAlignment(static_cast<gfx::HorizontalAlignment>(
      alignment_->GetSelectedIndex().value()));
}

void LabelExample::ElidingChanged() {
  const auto elide_behavior = static_cast<gfx::ElideBehavior>(
      elide_behavior_->GetSelectedIndex().value());
  // Multiline labels only support NO_ELIDE and ELIDE_TAIL (see
  // Label::SetMultiLine()) so uncheck and disable the "Multiline" checkbox
  // for other elide behaviors.
  const bool multiline_allowed =
      elide_behavior == gfx::NO_ELIDE || elide_behavior == gfx::ELIDE_TAIL;
  if (!multiline_allowed) {
    multiline_->SetChecked(false);
    custom_label_->SetMultiLine(false);
  }
  multiline_->SetEnabled(multiline_allowed);

  // Text selection is broken for elide behaviors that remove text from the
  // beginning or middle of the string, since the text to display index mapping
  // is not updated (see crbug.com/1085014), so uncheck and disable the
  // "Selectable" checkbox for those elide behaviors.
  const bool selection_allowed = elide_behavior != gfx::ELIDE_HEAD &&
                                 elide_behavior != gfx::ELIDE_MIDDLE &&
                                 elide_behavior != gfx::ELIDE_EMAIL;
  if (!selection_allowed) {
    selectable_->SetChecked(false);
    custom_label_->SetSelectable(false);
  }
  selectable_->SetEnabled(selection_allowed &&
                          custom_label_->IsSelectionSupported());

  custom_label_->SetElideBehavior(elide_behavior);
}

void LabelExample::OnViewThemeChanged(View* observed_view) {
  auto* const cp = observed_view->GetColorProvider();
  gfx::ShadowValues shadows = {
      gfx::ShadowValue(
          gfx::Vector2d(), 1,
          cp->GetColor(ExamplesColorIds::kColorLabelExampleUpperShadow)),
      gfx::ShadowValue(
          gfx::Vector2d(2, 2), 0,
          cp->GetColor(ExamplesColorIds::kColorLabelExampleLowerShadow))};
  label_->SetShadows(shadows);
}

void LabelExample::OnViewIsDeleting(View* observed_view) {
  observer_.Reset();
}

}  // namespace views::examples
