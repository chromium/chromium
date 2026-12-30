// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/controls/button/md_text_button_with_down_arrow.h"

#include <utility>

#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_id.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/vector_icons.h"

namespace views {
constexpr int kDropdownArrowSize = 20;

MdTextButtonWithDownArrow::MdTextButtonWithDownArrow(PressedCallback callback,
                                                     const std::u16string& text)
    : MdTextButton(std::move(callback), text) {
  SetHorizontalAlignment(gfx::ALIGN_RIGHT);
  SetImageLabelSpacing(LayoutProvider::Get()->GetDistanceMetric(
      DISTANCE_DROPDOWN_BUTTON_LABEL_ARROW_SPACING));
  MdTextButton::SetImageModel(
      Button::STATE_NORMAL,
      ui::ImageModel::FromVectorIcon(
          kArrowDropDownIcon, ui::kColorLabelForeground, kDropdownArrowSize));

  // Reduce padding between the drop arrow and the right border.
  const gfx::Insets original_padding = GetInsets();
  SetCustomPadding(
      gfx::Insets::TLBR(original_padding.top(),
                        LayoutProvider::Get()->GetDistanceMetric(
                            DISTANCE_DROPDOWN_BUTTON_LEFT_MARGIN),
                        original_padding.bottom(),
                        LayoutProvider::Get()->GetDistanceMetric(
                            DISTANCE_DROPDOWN_BUTTON_RIGHT_MARGIN)));
}

MdTextButtonWithDownArrow::~MdTextButtonWithDownArrow() = default;

BEGIN_METADATA(MdTextButtonWithDownArrow)
END_METADATA

}  // namespace views
