// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/slider_example.h"

#include <memory>
#include <string>

#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/slider.h"
#include "ui/views/examples/example_layout.h"
#include "ui/views/examples/grit/views_examples_resources.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view.h"

namespace views::examples {

namespace {

constexpr int kSpacing = 3;

}  // namespace

SliderExample::SliderExample() = default;

SliderExample::~SliderExample() = default;

void SliderExample::CreateExampleView(View* container) {
  // Returns a row with a label that shows the value of a slider.
  auto slider_row = [this](int name_id, Slider::RenderingStyle style,
                           raw_ptr<Label>* label, raw_ptr<Slider>* slider) {
    const std::u16string name = l10n_util::GetStringUTF16(name_id);
    return Builder<BoxLayoutView>()
        .SetBetweenChildSpacing(kSpacing)
        .AddChildren(
            Builder<Label>().CopyAddressTo(label).SetText(name),
            // The listener can only be passed to the constructor.
            Builder<Slider>(std::make_unique<Slider>(this))
                .CopyAddressTo(slider)
                .SetValue(0.5)
                .SetRenderingStyle(style)
                .SetAccessibleName(name, ax::mojom::NameFrom::kAttribute));
  };

  Builder<View>(container)
      .AddChild(
          CreateExampleLayout().SetBetweenChildSpacing(kSpacing).AddChildren(
              slider_row(IDS_SLIDER_DEFAULT_SLIDER_LABEL,
                         Slider::RenderingStyle::kDefaultStyle, &label_default_,
                         &slider_default_),
              slider_row(IDS_SLIDER_MINIMAL_SLIDER_LABEL,
                         Slider::RenderingStyle::kMinimalStyle, &label_minimal_,
                         &slider_minimal_)))
      .BuildChildren();
}

void SliderExample::SliderValueChanged(Slider* sender,
                                       float value,
                                       float old_value,
                                       SliderChangeReason reason) {
  auto* const label =
      (sender == slider_default_) ? label_default_.get() : label_minimal_.get();
  label->SetText(base::ASCIIToUTF16(base::StringPrintf("%.3lf", value)));
}

}  // namespace views::examples
