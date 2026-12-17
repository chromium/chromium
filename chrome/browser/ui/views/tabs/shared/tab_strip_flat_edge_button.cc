// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/shared/tab_strip_flat_edge_button.h"

#include <string>
#include <utility>

#include "chrome/browser/ui/actions/chrome_action_properties.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/views/toolbar/toolbar_ink_drop_util.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "ui/actions/actions.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/views/actions/action_view_interface.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/background.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/label_button_border.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_targeter.h"
#include "ui/views/widget/widget.h"

namespace {
constexpr int kButtonWithLabelPadding = 5;

class TabStripFlatEdgeButtonActionViewInterface
    : public views::ButtonActionViewInterface {
 public:
  explicit TabStripFlatEdgeButtonActionViewInterface(
      TabStripFlatEdgeButton* action_view)
      : views::ButtonActionViewInterface(action_view),
        action_view_(action_view) {}
  ~TabStripFlatEdgeButtonActionViewInterface() override = default;

  // views::ButtonActionViewInterface:
  void ActionItemChangedImpl(actions::ActionItem* action_item) override {
    // Sync enabled state and tooltip directly instead of calling
    // ButtonActionViewInterface::ActionItemChangedImpl(). That keeps shared
    // ActionItem visibility from overwriting view-local visibility (e.g.
    // tab-strip pin state in TabStripComboButton), and label text is set
    // manually below when there is space.
    action_view_->SetEnabled(action_item->GetEnabled());
    if (std::u16string tooltip_text(action_item->GetTooltipText());
        !tooltip_text.empty()) {
      action_view_->SetTooltipText(std::move(tooltip_text));
    }
    action_view_->SetLabelText(std::u16string(action_item->GetText()));

    if (action_item->GetImage().IsVectorIcon()) {
      action_view_->UpdateIcon(action_item->GetImage());
    }
  }

  void OnViewChangedImpl(actions::ActionItem* action_item) override {
    ButtonActionViewInterface::OnViewChangedImpl(action_item);

    if (action_item->GetImage().IsVectorIcon()) {
      action_view_->UpdateIcon(action_item->GetImage());
    }
  }

  void InvokeActionImpl(actions::ActionItem* action_item) override {
    action_view_->NotifyWillInvokeAction();
    action_item->InvokeAction(
        actions::ActionInvocationContext::Builder()
            .SetProperty(chrome::kActionInvocationSourceKey,
                         chrome::ActionInvocationSource::kViewButton)
            .Build());
  }

 private:
  raw_ptr<TabStripFlatEdgeButton> action_view_ = nullptr;
};
}  // namespace

TabStripFlatEdgeButton::TabStripFlatEdgeButton()
    : foreground_frame_active_color_id_(
          kColorTabSearchButtonCRForegroundFrameActive),
      foreground_frame_inactive_color_id_(
          kColorTabSearchButtonCRForegroundFrameInactive),
      background_frame_active_color_id_(
          kColorNewTabButtonCRBackgroundFrameActive),
      background_frame_inactive_color_id_(
          kColorNewTabButtonCRBackgroundFrameInactive) {
  SetEventTargeter(std::make_unique<views::ViewTargeter>(this));
  ConfigureInkDrop(
      this, std::make_unique<views::RoundRectHighlightPathGenerator>(
                gfx::Insets(), GetButtonCornerRadii()));
  ConfigureToolbarInkdropForRefresh2023(
      this, kColorTabStripControlButtonInkDrop,
      kColorTabStripControlButtonInkDropRipple);
  SetIconSize(
      GetLayoutConstant(LayoutConstant::kVerticalTabStripComboButtonIconSize));
  SetImageLabelSpacing(kButtonWithLabelPadding);
  SetInsets(gfx::Insets());
}

TabStripFlatEdgeButton::~TabStripFlatEdgeButton() = default;

gfx::Size TabStripFlatEdgeButton::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  const int raw_button_size = button_size_.value_or(GetLayoutConstant(
      LayoutConstant::kVerticalTabStripTopContainerButtonSize));
  gfx::Size size(raw_button_size, raw_button_size);

  if (expansion_orientation_ == views::LayoutOrientation::kHorizontal) {
    size.set_width(size.width() * expansion_factor_);
  } else {
    size.set_height(size.height() * expansion_factor_);
  }
  if (!size.IsEmpty()) {
    size.Enlarge(outer_insets_.width(), outer_insets_.height());
  }
  return size;
}

std::unique_ptr<views::ActionViewInterface>
TabStripFlatEdgeButton::GetActionViewInterface() {
  return std::make_unique<TabStripFlatEdgeButtonActionViewInterface>(this);
}

void TabStripFlatEdgeButton::UpdateIcon(const ui::ImageModel& icon_image) {
  CHECK(icon_image.IsVectorIcon());

  const ui::ImageModel image_model =
      ui::ImageModel::FromVectorIcon(*icon_image.GetVectorIcon().vector_icon(),
                                     GetForegroundColor(), icon_size_);

  SetImageModel(views::Button::STATE_NORMAL, image_model);
  SetImageModel(views::Button::STATE_HOVERED, image_model);
  SetImageModel(views::Button::STATE_PRESSED, image_model);
  SetImageModel(views::Button::STATE_DISABLED, image_model);
}

void TabStripFlatEdgeButton::SetButtonSize(int button_size) {
  if (button_size_ == button_size) {
    return;
  }
  button_size_ = button_size;
  PreferredSizeChanged();
}

void TabStripFlatEdgeButton::SetInsets(const gfx::Insets& insets) {
  internal_insets_ = insets;
  UpdateBorder();
}

void TabStripFlatEdgeButton::SetOuterInsets(const gfx::Insets& outer_insets) {
  if (outer_insets_ == outer_insets) {
    return;
  }
  outer_insets_ = outer_insets;
  UpdateBorder();
  UpdateHighlightPathAndInkDrop();
  PreferredSizeChanged();
}

void TabStripFlatEdgeButton::SetExtendHitTestToTop(
    bool extend_hit_test_to_top) {
  extend_hit_test_to_top_ = extend_hit_test_to_top;
}

void TabStripFlatEdgeButton::SetIconOpacity(float opacity) {
  if (!image_container_view()->layer()) {
    image_container_view()->SetPaintToLayer();
    image_container_view()->layer()->SetFillsBoundsOpaquely(false);
  }
  image_container_view()->layer()->SetOpacity(opacity);
}

void TabStripFlatEdgeButton::SetExpansionFactor(float factor) {
  if (expansion_factor_ == factor) {
    return;
  }
  expansion_factor_ = factor;
  PreferredSizeChanged();
}

void TabStripFlatEdgeButton::SetExpansionOrientation(
    views::LayoutOrientation orientation) {
  if (expansion_orientation_ == orientation) {
    return;
  }
  expansion_orientation_ = orientation;
  PreferredSizeChanged();
}

void TabStripFlatEdgeButton::SetFlatEdgeFactor(float factor) {
  if (flat_edge_factor_ == factor) {
    return;
  }
  flat_edge_factor_ = factor;

  UpdateHighlightPathAndInkDrop();
}

void TabStripFlatEdgeButton::SetShouldShowLabel(bool show_label) {
  should_show_label_ = show_label;
  if (should_show_label_) {
    label()->SetPaintToLayer();
    label()->SetSkipSubpixelRenderingOpacityCheck(true);
    label()->layer()->SetFillsBoundsOpaquely(false);
    label()->SetSubpixelRenderingEnabled(false);
  }
}

base::CallbackListSubscription
TabStripFlatEdgeButton::RegisterWillInvokeActionCallback(
    base::RepeatingClosure callback) {
  return will_invoke_action_callback_list_.Add(std::move(callback));
}

void TabStripFlatEdgeButton::NotifyWillInvokeAction() {
  will_invoke_action_callback_list_.Notify();
}

void TabStripFlatEdgeButton::OnPaintBackground(gfx::Canvas* canvas) {
  if (paint_transparent_) {
    return;
  }
  const SkColor color = GetColorProvider()->GetColor(GetBackgroundColor());

  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setStyle(cc::PaintFlags::kFill_Style);
  flags.setColor(color);

  canvas->sk_canvas()->drawRRect(GetButtonShape(), flags);
}

void TabStripFlatEdgeButton::OnThemeChanged() {
  views::LabelButton::OnThemeChanged();
  const std::optional<ui::ImageModel>& model =
      GetImageModel(views::Button::STATE_NORMAL);
  if (model && model->IsVectorIcon()) {
    UpdateIcon(*model);
  }
  if (should_show_label_) {
    UpdateLabelColor();
  }
  const bool frame_active = GetWidget() && GetWidget()->ShouldPaintAsActive();
  ConfigureToolbarInkdropForRefresh2023(
      this,
      frame_active ? kColorTabStripControlButtonInkDrop
                   : kColorTabStripControlButtonInkDropFrameInactive,
      frame_active ? kColorTabStripControlButtonInkDropRipple
                   : kColorTabStripControlButtonInkDropRippleFrameInactive);
  SchedulePaint();
}

bool TabStripFlatEdgeButton::GetHitTestMask(SkPath* mask) const {
  gfx::Rect rect = GetButtonBounds();
  gfx::RoundedCornersF corner_radii = GetButtonCornerRadii();
  if (extend_hit_test_to_top_ && IsFrameCondensed()) {
    rect.SetVerticalBounds(0, rect.bottom());
    corner_radii.set_upper_left(0.0f);
    corner_radii.set_upper_right(0.0f);
  }
  *mask = SkPath::RRect(gfx::RoundedRectToSkRRect(rect, corner_radii));
  return true;
}

bool TabStripFlatEdgeButton::IsFrameCondensed() const {
  return false;
}

void TabStripFlatEdgeButton::SetFlatEdge(FlatEdge flat_edge) {
  if (flat_edge_ == flat_edge) {
    return;
  }
  flat_edge_ = flat_edge;

  UpdateHighlightPathAndInkDrop();
}

void TabStripFlatEdgeButton::SetCornerRadius(float corner_radius) {
  if (corner_radius_ == corner_radius) {
    return;
  }
  corner_radius_ = corner_radius;

  UpdateHighlightPathAndInkDrop();
}

void TabStripFlatEdgeButton::UpdateHighlightPathAndInkDrop() {
  SetProperty(views::kHighlightPathGeneratorKey,
              std::make_unique<views::RoundRectHighlightPathGenerator>(
                  outer_insets_, GetButtonCornerRadii()));
  // The ink drop doesn't automatically pick up on rounded corner changes, so
  // we need to manually notify it here.
  if (GetWidget() && views::InkDrop::Get(this)->HasInkDrop()) {
    views::InkDrop::Get(this)->GetInkDrop()->HostSizeChanged(size());
  }

  SchedulePaint();
}

void TabStripFlatEdgeButton::SetPaintTransparent(bool paint_transparent) {
  if (paint_transparent_ == paint_transparent) {
    return;
  }
  paint_transparent_ = paint_transparent;
  SchedulePaint();
}

void TabStripFlatEdgeButton::SetIconSize(int icon_size) {
  if (icon_size_ == icon_size) {
    return;
  }
  icon_size_ = icon_size;

  const std::optional<ui::ImageModel>& model =
      GetImageModel(views::Button::STATE_NORMAL);
  if (model && model->IsVectorIcon()) {
    UpdateIcon(*model);
  }
}

void TabStripFlatEdgeButton::SetLabelText(const std::u16string& text) {
  if (label_text_ == text) {
    return;
  }
  label_text_ = text;
  UpdateLabel(width() > CalculatePreferredSize({}).width());
}

void TabStripFlatEdgeButton::OnBoundsChanged(const gfx::Rect& previous_bounds) {
  UpdateLabel(width() > CalculatePreferredSize({}).width());
}

void TabStripFlatEdgeButton::AddedToWidget() {
  paint_as_active_subscription_ =
      GetWidget()->RegisterPaintAsActiveChangedCallback(base::BindRepeating(
          &TabStripFlatEdgeButton::OnThemeChanged, base::Unretained(this)));
}

void TabStripFlatEdgeButton::RemovedFromWidget() {
  paint_as_active_subscription_ = {};
}

void TabStripFlatEdgeButton::SetForegroundFrameActiveColorId(
    ui::ColorId color_id) {
  if (foreground_frame_active_color_id_ == color_id) {
    return;
  }
  foreground_frame_active_color_id_ = color_id;
  OnThemeChanged();
}

void TabStripFlatEdgeButton::SetForegroundFrameInactiveColorId(
    ui::ColorId color_id) {
  if (foreground_frame_inactive_color_id_ == color_id) {
    return;
  }
  foreground_frame_inactive_color_id_ = color_id;
  OnThemeChanged();
}

void TabStripFlatEdgeButton::SetBackgroundFrameActiveColorId(
    ui::ColorId color_id) {
  if (background_frame_active_color_id_ == color_id) {
    return;
  }
  background_frame_active_color_id_ = color_id;
  SchedulePaint();
}

void TabStripFlatEdgeButton::SetBackgroundFrameInactiveColorId(
    ui::ColorId color_id) {
  if (background_frame_inactive_color_id_ == color_id) {
    return;
  }
  background_frame_inactive_color_id_ = color_id;
  SchedulePaint();
}

ui::ColorId TabStripFlatEdgeButton::GetForegroundColor() const {
  return GetWidget() && GetWidget()->ShouldPaintAsActive()
             ? foreground_frame_active_color_id_
             : foreground_frame_inactive_color_id_;
}

ui::ColorId TabStripFlatEdgeButton::GetBackgroundColor() const {
  return GetWidget() && GetWidget()->ShouldPaintAsActive()
             ? background_frame_active_color_id_
             : background_frame_inactive_color_id_;
}

gfx::RoundedCornersF TabStripFlatEdgeButton::GetButtonCornerRadii() const {
  constexpr float kFlatRadius = 2.0f;
  const float rounded_radius = corner_radius_.value_or(10.0f);
  float flat_radius = kFlatRadius + ((rounded_radius - kFlatRadius) *
                                     (1.0f - flat_edge_factor_));

  switch (flat_edge_) {
    case FlatEdge::kNone:
      return gfx::RoundedCornersF(rounded_radius, rounded_radius,
                                  rounded_radius, rounded_radius);
    case FlatEdge::kTop:
      return gfx::RoundedCornersF(flat_radius, flat_radius, rounded_radius,
                                  rounded_radius);
    case FlatEdge::kLeft:
      return gfx::RoundedCornersF(flat_radius, rounded_radius, rounded_radius,
                                  flat_radius);
    case FlatEdge::kBottom:
      return gfx::RoundedCornersF(rounded_radius, rounded_radius, flat_radius,
                                  flat_radius);
    case FlatEdge::kRight:
      return gfx::RoundedCornersF(rounded_radius, flat_radius, flat_radius,
                                  rounded_radius);
  }
}

gfx::Rect TabStripFlatEdgeButton::GetButtonBounds() const {
  gfx::Rect bounds = GetLocalBounds();
  bounds.Inset(outer_insets_);
  return bounds;
}

SkRRect TabStripFlatEdgeButton::GetButtonShape() const {
  return gfx::RoundedRectToSkRRect(GetButtonBounds(), GetButtonCornerRadii());
}

void TabStripFlatEdgeButton::UpdateBorder() {
  std::unique_ptr<views::LabelButtonBorder> border = CreateDefaultBorder();
  border->set_insets(internal_insets_ + outer_insets_);
  SetBorder(std::move(border));
}

void TabStripFlatEdgeButton::UpdateLabel(bool should_show) {
  if (!should_show_label_) {
    return;
  }
  if (should_show == GetText().empty()) {
    SetHorizontalAlignment(should_show ? gfx::ALIGN_LEFT : gfx::ALIGN_CENTER);
    SetInsets(should_show ? gfx::Insets::VH(0, kButtonWithLabelPadding)
                          : gfx::Insets());
  }
  auto label = should_show ? label_text_ : std::u16string();
  if (label != GetText()) {
    SetText(label);
  }
  if (should_show) {
    UpdateLabelColor();
  }
}

void TabStripFlatEdgeButton::UpdateLabelColor() {
  const ui::ColorId color_id = GetForegroundColor();
  SetTextColor(views::Button::STATE_NORMAL, color_id);
  SetTextColor(views::Button::STATE_HOVERED, color_id);
  SetTextColor(views::Button::STATE_PRESSED, color_id);
  SetTextColor(views::Button::STATE_DISABLED, color_id);
}

BEGIN_METADATA(TabStripFlatEdgeButton)
END_METADATA
