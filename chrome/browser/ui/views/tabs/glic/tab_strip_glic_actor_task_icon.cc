// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/glic/tab_strip_glic_actor_task_icon.h"

#include <algorithm>
#include <string>
#include <utility>

#include "base/auto_reset.h"
#include "base/feature_list.h"
#include "base/time/time.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/views/tabs/glic/glic_actor_constants.h"
#include "chrome/common/chrome_features.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/tween.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view_class_properties.h"

namespace glic {

BASE_FEATURE(kGlicActorTaskIconUseGlicButtonAltIconBackgroundColor,
             base::FEATURE_ENABLED_BY_DEFAULT);

TabStripGlicActorTaskIcon::TabStripGlicActorTaskIcon(
    BrowserWindowInterface* browser_window_interface,
    PressedCallback pressed_callback,
    base::RepeatingClosure animation_done_callback)
    : GlicActorTaskIcon<TabStripNudgeButton>(browser_window_interface,
                                             /* TabStripNudgeButton args */
                                             browser_window_interface,
                                             std::move(pressed_callback),
                                             views::Button::PressedCallback(),
                                             std::u16string(),
                                             kGlicActorTaskIconElementId,
                                             Edge::kNone,
                                             kCursorSparkIcon,
                                             /*show_close_button=*/false),
      browser_window_interface_(browser_window_interface),
      animation_done_callback_(std::move(animation_done_callback)) {
  SetTaskIconToDefault();

  // The task icon will only ever be shown with the GlicButton, so can always
  // set the corner radii for split button styling.
  SetLeftRightCornerRadii(kSplitButtonFlatEdgeRadius,
                          kSplitButtonRoundedEdgeRadius);
  TabStripControlButton::SetInkdropHoverColorId(
      kColorTabBackgroundInactiveHoverFrameActive);

  UpdateColors();
}

void TabStripGlicActorTaskIcon::ApplyPendingVisualState(WidthState state) {
  switch (state) {
    case WidthState::kHidden:
      pending_nudge_label_.clear();
      pending_icon_ = nullptr;
      icon_state_icon_ = nullptr;
      break;
    case WidthState::kIcon:
      if (!GetIsShowingNudge()) {
        if (const gfx::VectorIcon* icon = icon_state_icon_
                                              ? icon_state_icon_.get()
                                              : pending_icon_.get()) {
          SetVectorIcon(*icon);
        }
      }
      break;
    case WidthState::kNudge:
      if (pending_icon_) {
        SetVectorIcon(*pending_icon_);
      }
      SetIsShowingNudge(true);
      if (!pending_nudge_label_.empty()) {
        GlicActorTaskIcon<TabStripNudgeButton>::ShowNudgeLabel(
            pending_nudge_label_);
      }
      break;
  }
}

void TabStripGlicActorTaskIcon::AnimateToWidthState(WidthState new_state,
                                                    bool animate) {
  if (target_width_state_ == new_state && (!IsAnimating() || animate)) {
    ApplyPendingVisualState(new_state);
    if (new_state == WidthState::kNudge) {
      UpdateLabelOpacity();
    }
    return;
  }

  const WidthState previous_state = target_width_state_;
  const int current_width =
      (previous_state == WidthState::kHidden && !IsAnimating())
          ? GetInsets().width()
          : CalculatePreferredSize(views::SizeBounds()).width();
  ApplyPendingVisualState(new_state);

  const int target_width =
      GetTargetPreferredSize(new_state, views::SizeBounds()).width();
  is_entry_or_exit_animation_ =
      (new_state == WidthState::kHidden) ||
      (previous_state == WidthState::kHidden && new_state == WidthState::kIcon);
  target_width_state_ = new_state;
  const bool should_snap =
      !animate || !gfx::Animation::ShouldRenderRichAnimation() ||
      gfx::ScopedAnimationDurationScaleMode::duration_multiplier() == 0.0f ||
      current_width == target_width;
  start_width_ = should_snap ? target_width : current_width;
  {
    base::AutoReset<bool> resetting(&is_resetting_animation_, true);
    width_animation_.Reset(should_snap ? 1.0 : 0.0);
  }
  if (should_snap) {
    HandleAnimationEnded();
    return;
  }

  constexpr base::TimeDelta kWidthExpandDuration = base::Milliseconds(500);
  constexpr base::TimeDelta kWidthHideDuration = base::Milliseconds(250);
  width_animation_.SetTweenType(gfx::Tween::Type::ACCEL_20_DECEL_100);
  width_animation_.SetSlideDuration(new_state == WidthState::kHidden
                                        ? kWidthHideDuration
                                        : kWidthExpandDuration);
  width_animation_.Show();
  UpdateLabelOpacity();
  PreferredSizeChanged();
}

void TabStripGlicActorTaskIcon::SetSecondaryIcon(const gfx::VectorIcon& icon) {
  pending_icon_ = &icon;
}

void TabStripGlicActorTaskIcon::ShowNudgeLabel(
    const std::u16string& nudge_label) {
  pending_nudge_label_ = nudge_label;
}

void TabStripGlicActorTaskIcon::SetTaskIconToDefault() {
  pending_nudge_label_.clear();
  icon_state_icon_ = pending_icon_;
  if (GetIsShowingNudge()) {
    // Preserve the nudge label, tooltip, and colors until the kNudge -> kIcon
    // collapse finishes (or FinalizeHideGlicSecondaryButton clears it).
    return;
  }
  GlicActorTaskIcon<TabStripNudgeButton>::SetTaskIconToDefault();
}

gfx::Size TabStripGlicActorTaskIcon::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  const gfx::Size target_size =
      GetTargetPreferredSize(target_width_state_, available_size);
  if (target_width_state_ == WidthState::kHidden && !IsAnimating()) {
    return gfx::Size(0, target_size.height());
  }
  const int width = IsAnimating() ? width_animation_.CurrentValueBetween(
                                        start_width_, target_size.width())
                                  : target_size.width();
  return gfx::Size(width, target_size.height());
}

gfx::Size TabStripGlicActorTaskIcon::GetTargetPreferredSize(
    WidthState state,
    const views::SizeBounds& available_size) const {
  const int full_width =
      GetLayoutManager()->GetPreferredSize(this, available_size).width();
  const int height = TabStripNudgeButton::CalculatePreferredSize(
                         views::SizeBounds(full_width, available_size.height()))
                         .height();
  switch (state) {
    case WidthState::kHidden:
      return gfx::Size(GetInsets().width(), height);
    case WidthState::kIcon:
      return gfx::Size(height, height);
    case WidthState::kNudge:
      return gfx::Size(std::max(height, full_width), height);
  }
}

void TabStripGlicActorTaskIcon::WidthAnimationDelegate::AnimationProgressed(
    const gfx::Animation* animation) {
  icon_->UpdateLabelOpacity();
  icon_->PreferredSizeChanged();
}

void TabStripGlicActorTaskIcon::WidthAnimationDelegate::AnimationEnded(
    const gfx::Animation* animation) {
  icon_->HandleAnimationEnded();
}

void TabStripGlicActorTaskIcon::WidthAnimationDelegate::AnimationCanceled(
    const gfx::Animation* animation) {
  if (!icon_->is_resetting_animation_) {
    icon_->HandleAnimationEnded();
  }
}

TabStripGlicActorTaskIcon::WidthAnimationDelegate::WidthAnimationDelegate(
    TabStripGlicActorTaskIcon& icon)
    : views::AnimationDelegateViews(&icon), icon_(icon) {}

TabStripGlicActorTaskIcon::WidthAnimationDelegate::~WidthAnimationDelegate() =
    default;

void TabStripGlicActorTaskIcon::UpdateLabelOpacity() {
  ui::Layer* layer = label()->layer();
  if (!layer) {
    return;
  }
  if (!GetIsShowingNudge()) {
    layer->SetOpacity(0.0f);
    return;
  }
  if (!IsAnimating()) {
    layer->SetOpacity(target_width_state_ == WidthState::kNudge ? 1.0f : 0.0f);
    return;
  }
  constexpr float kLabelFadeWidth = 10.0f;
  const int nudge_width =
      GetTargetPreferredSize(WidthState::kNudge, views::SizeBounds()).width();
  const int current_width = CalculatePreferredSize(views::SizeBounds()).width();
  layer->SetOpacity(std::clamp(
      (current_width - (nudge_width - kLabelFadeWidth)) / kLabelFadeWidth, 0.0f,
      1.0f));
}

void TabStripGlicActorTaskIcon::HandleAnimationEnded() {
  if (target_width_state_ == WidthState::kIcon) {
    if (GetIsShowingNudge()) {
      SetIsShowingNudge(false);
      GlicActorTaskIcon<TabStripNudgeButton>::SetTaskIconToDefault();
    }
    ApplyPendingVisualState(WidthState::kIcon);
  }
  UpdateLabelOpacity();
  PreferredSizeChanged();
  animation_done_callback_.Run();
}

gfx::SlideAnimation*
TabStripGlicActorTaskIcon::GetExpansionAnimationForTesting() {
  return &width_animation_;
}

float TabStripGlicActorTaskIcon::GetLabelOpacityForTesting() const {
  return label()->layer() ? label()->layer()->opacity() : 1.0f;
}

bool TabStripGlicActorTaskIcon::GetIsShowingNudge() const {
  return is_showing_nudge_;
}

void TabStripGlicActorTaskIcon::SetIsShowingNudge(bool is_showing) {
  if (!is_showing) {
    SetText(std::u16string());
  }
  is_showing_nudge_ = is_showing;
  PreferredSizeChanged();
}

void TabStripGlicActorTaskIcon::SetDefaultColors() {
  if (ShouldUseGlicButtonAltIconBackgroundColor()) {
    SetForegroundFrameActiveColorId(ui::kColorSysOnSurface);
    SetBackgroundFrameActiveColorId(ui::kColorSysBase);
    SetTextColor(STATE_DISABLED, ui::kColorLabelForegroundDisabled);
  } else {
    SetForegroundFrameActiveColorId(kColorNewTabButtonForegroundFrameActive);
    SetBackgroundFrameActiveColorId(kColorNewTabButtonCRBackgroundFrameActive);
  }
  SetForegroundFrameInactiveColorId(kColorNewTabButtonForegroundFrameInactive);
  SetBackgroundFrameInactiveColorId(
      kColorNewTabButtonCRBackgroundFrameInactive);
}

void TabStripGlicActorTaskIcon::NotifyClick(const ui::Event& event) {
  // TabStripControlButton manipulates the ink drop in its NotifyClick(), so
  // if we're using the ink drop to show the button's pressed state, skip
  // TabStripControlButton::NotifyClick() and just call the base
  // NotifyClick().
  LabelButton::NotifyClick(event);
}

gfx::Rect TabStripGlicActorTaskIcon::GetAnchorBoundsInScreen() const {
  gfx::Rect bounds = GetBoundsInScreen();
  bounds.Inset(GetInsets());
  return bounds;
}

bool TabStripGlicActorTaskIcon::ShouldUseGlicButtonAltIconBackgroundColor() {
  return base::FeatureList::IsEnabled(
      kGlicActorTaskIconUseGlicButtonAltIconBackgroundColor);
}

TabStripGlicActorTaskIcon::~TabStripGlicActorTaskIcon() {
  is_resetting_animation_ = true;
}

BEGIN_METADATA(TabStripGlicActorTaskIcon)
END_METADATA

}  // namespace glic
