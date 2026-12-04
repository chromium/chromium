// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/toolbar_glic_actor_task_icon.h"

#include <utility>

#include "base/functional/callback.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/views/glic/glic_actor_task_icon.h"
#include "chrome/browser/ui/views/toolbar/toolbar_button.h"
#include "ui/base/metadata/metadata_impl_macros.h"

namespace glic {

ToolbarGlicActorTaskIcon::ToolbarGlicActorTaskIcon(
    BrowserWindowInterface* browser_window_interface,
    PressedCallback pressed_callback)
    : GlicActorTaskIcon<ToolbarButton>(browser_window_interface,
                                       pressed_callback) {
  SetImageLabelSpacing(0);
  SetVectorIcon(kCursorSparkIcon);
  SetTaskIconToDefault();

  // The task icon will only ever be shown with the GlicButton, so can always
  // set the corner radii for split button styling.
  SetLeftRightCornerRadii(kSplitLeftEdgeRadius, GetSplitRoundedEdgeRadius());
  SetInkdropHoverColorId(kColorTabBackgroundInactiveHoverFrameActive);

  UpdateColors();
}

ToolbarGlicActorTaskIcon::~ToolbarGlicActorTaskIcon() = default;

void ToolbarGlicActorTaskIcon::SetVisible(bool visible) {
  views::View::SetVisible(visible);
}

bool ToolbarGlicActorTaskIcon::IsVisible() const {
  return views::View::GetVisible();
}

void ToolbarGlicActorTaskIcon::SetIsShowingNudge(bool is_showing) {
  if (!is_showing) {
    SetTaskIconToDefault();
  }
  GlicActorTaskIcon<ToolbarButton>::SetIsShowingNudge(is_showing);
  PreferredSizeChanged();
}

bool ToolbarGlicActorTaskIcon::GetIsShowingNudge() const {
  return is_showing_nudge_;
}

void ToolbarGlicActorTaskIcon::ShowNudgeLabel(
    const std::u16string& nudge_label) {
  GlicActorTaskIcon<ToolbarButton>::ShowNudgeLabel(nudge_label);
}

void ToolbarGlicActorTaskIcon::SetTaskIconToDefault() {
  GlicActorTaskIcon<ToolbarButton>::SetTaskIconToDefault();
}

void ToolbarGlicActorTaskIcon::SetPressedState(bool is_pressed) {
  GlicActorTaskIcon<ToolbarButton>::SetPressedState(is_pressed);
}

bool ToolbarGlicActorTaskIcon::CanShowActivityListBubble() const {
  return IsVisible();
}

void ToolbarGlicActorTaskIcon::GetBubbleAnchorAsync(
    base::OnceCallback<void(views::BubbleAnchor)> callback) {
  std::move(callback).Run(views::BubbleAnchor(this));
}

void ToolbarGlicActorTaskIcon::AddedToWidget() {
  split_rounded_edge_radius_ = GetRoundedCornerRadius();
  SetLeftRightCornerRadii(kSplitLeftEdgeRadius, GetSplitRoundedEdgeRadius());

  SetDefaultBackgroundColorId(kColorToolbarGlicButtonBackgroundDefault);
  if (GetColorProvider()) {
    UpdateIcon();
  }
  GlicActorTaskIcon<ToolbarButton>::AddedToWidget();
}

gfx::Size ToolbarGlicActorTaskIcon::GetMinimumSize() const {
  int size = GetLayoutConstant(LayoutConstant::kToolbarButtonHeight) +
             kActorNudgeLabelMargin;
  return gfx::Size(size, size);
}

void ToolbarGlicActorTaskIcon::SetForegroundFrameActiveColorId(
    ui::ColorId new_color_id) {
  UpdateColors();
}

void ToolbarGlicActorTaskIcon::SetForegroundFrameInactiveColorId(
    ui::ColorId new_color_id) {
  UpdateColors();
}

void ToolbarGlicActorTaskIcon::SetBackgroundFrameActiveColorId(
    ui::ColorId new_color_id) {
  UpdateColors();
}

void ToolbarGlicActorTaskIcon::SetBackgroundFrameInactiveColorId(
    ui::ColorId new_color_id) {
  UpdateColors();
}

void ToolbarGlicActorTaskIcon::UpdateColors() {
  UpdateColorsAndInsets();
}

void ToolbarGlicActorTaskIcon::UpdateColorsAndInsets() {
  ToolbarButton::UpdateColorsAndInsets();
  label()->SetBorder(nullptr);
}

void ToolbarGlicActorTaskIcon::SetLeftRightCornerRadii(int left, int right) {
  left_corner_radius_ = left;
  right_corner_radius_ = right;
}

float ToolbarGlicActorTaskIcon::GetCornerRadiusFor(
    ToolbarButton::Edge edge) const {
  switch (edge) {
    case ToolbarButton::Edge::kLeft:
    case ToolbarButton::Edge::kTopLeft:
    case ToolbarButton::Edge::kBottomLeft:
      return left_corner_radius_.value_or(GetRoundedCornerRadius());
    case ToolbarButton::Edge::kRight:
    case ToolbarButton::Edge::kTopRight:
    case ToolbarButton::Edge::kBottomRight:
      return GetRoundedCornerRadius();
  }
}

int ToolbarGlicActorTaskIcon::GetSplitRoundedEdgeRadius() {
  return split_rounded_edge_radius_;
}

BEGIN_METADATA(ToolbarGlicActorTaskIcon)
END_METADATA
}  // namespace glic
