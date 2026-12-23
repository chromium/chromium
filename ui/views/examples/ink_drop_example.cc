// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/ink_drop_example.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "ui/events/event.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/animation/flood_fill_ink_drop_ripple.h"
#include "ui/views/animation/ink_drop_host.h"
#include "ui/views/animation/ink_drop_state.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/examples/example_layout.h"
#include "ui/views/examples/examples_color_id.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"

namespace views::examples {

InkDropExample::InkDropExample() = default;

InkDropExample::~InkDropExample() = default;

void InkDropExample::CreateExampleView(View* container) {
  auto state_button = [this](InkDropState state) {
    return Builder<MdTextButton>()
        .SetText(base::ASCIIToUTF16(ToString(state)))
        .SetCallback(base::BindRepeating(&InkDropExample::SetInkDropState,
                                         base::Unretained(this), state));
  };
  Builder<View>(container)
      .AddChild(
          CreateFillingExampleLayout().SetBetweenChildSpacing(10).AddChildren(
              Builder<View>()
                  .CopyAddressTo(&ink_drop_view_)
                  .SetBorder(CreateRoundedRectBorder(
                      1, 4, ExamplesColorIds::kColorInkDropExampleBorder))
                  .SetProperty(kBoxLayoutFlexKey, BoxLayoutFlexSpecification()),
              Builder<BoxLayoutView>()
                  .SetCrossAxisAlignment(BoxLayout::CrossAxisAlignment::kCenter)
                  .SetBetweenChildSpacing(10)
                  .SetPreferredSize(gfx::Size(0, 50))
                  .AddChildren(
                      state_button(InkDropState::HIDDEN),
                      state_button(InkDropState::ACTION_PENDING),
                      state_button(InkDropState::ACTION_TRIGGERED),
                      state_button(InkDropState::ALTERNATE_ACTION_PENDING),
                      state_button(InkDropState::ALTERNATE_ACTION_TRIGGERED),
                      state_button(InkDropState::ACTIVATED),
                      state_button(InkDropState::DEACTIVATED))))
      .BuildChildren();
  CreateInkDrop();
  InkDrop::Get(ink_drop_view_)
      ->SetBaseColor(ExamplesColorIds::kColorInkDropExampleBase);
}

void InkDropExample::CreateInkDrop() {
  auto ink_drop_host = std::make_unique<InkDropHost>(ink_drop_view_);
  ink_drop_host->SetMode(InkDropHost::InkDropMode::ON);
  InkDrop::Install(ink_drop_view_, std::move(ink_drop_host));
}

void InkDropExample::SetInkDropState(InkDropState state) {
  ui::MouseEvent event(
      ui::EventType::kMousePressed,
      gfx::PointF(ink_drop_view_->GetLocalBounds().CenterPoint()),
      gfx::PointF(ink_drop_view_->origin()), base::TimeTicks(), 0, 0);
  gfx::ScopedAnimationDurationScaleMode scale(
      gfx::ScopedAnimationDurationScaleMode::SLOW_DURATION);
  InkDrop::Get(ink_drop_view_)->AnimateToState(state, &event);
}

}  // namespace views::examples
