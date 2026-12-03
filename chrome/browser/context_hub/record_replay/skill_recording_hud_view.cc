// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_hub/record_replay/skill_recording_hud_view.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/functional/callback.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_host.h"
#include "ui/views/background.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/image_button_factory.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/layout/box_layout.h"

namespace context_hub {

SkillRecordingHudView::SkillRecordingHudView(
    base::RepeatingClosure on_done_clicked) {
  CHECK(on_done_clicked);
  constexpr int kDoneButtonWidth = 52;
  constexpr int kDoneButtonHeight = 36;
  constexpr float kDoneButtonRadius = 18.0f;
  constexpr int kDoneIconSize = 20;

  auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal));
  layout->set_main_axis_alignment(views::BoxLayout::MainAxisAlignment::kCenter);
  layout->set_cross_axis_alignment(
      views::BoxLayout::CrossAxisAlignment::kCenter);

  std::unique_ptr<views::ImageButton> done_button =
      views::CreateVectorImageButton(std::move(on_done_clicked));
  done_button->SetPreferredSize(gfx::Size(kDoneButtonWidth, kDoneButtonHeight));
  done_button->SetBackground(views::CreateRoundedRectBackground(
      ui::kColorSysPrimary, kDoneButtonRadius));
  views::InstallPillHighlightPathGenerator(done_button.get());
  views::InkDrop::Get(done_button.get())
      ->SetLayerRegion(views::LayerRegion::kAbove);
  done_button->SetFlipCanvasOnPaintForRTLUI(false);
  views::SetImageFromVectorIconWithColor(
      done_button.get(), kCheckIcon, kDoneIconSize,
      {ui::kColorSysOnPrimary, ui::kColorSysStateDisabled,
       ui::kColorSysOnPrimary});
  done_button->SetTooltipText(u"Done");
  done_button->GetViewAccessibility().SetName(u"Done recording");
  done_button_ = AddChildView(std::move(done_button));
}

SkillRecordingHudView::~SkillRecordingHudView() = default;

BEGIN_METADATA(SkillRecordingHudView)
END_METADATA

}  // namespace context_hub
