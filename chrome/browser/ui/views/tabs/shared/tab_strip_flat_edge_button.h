// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_SHARED_TAB_STRIP_FLAT_EDGE_BUTTON_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_SHARED_TAB_STRIP_FLAT_EDGE_BUTTON_H_

#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/layout/layout_types.h"
#include "ui/views/masked_targeter_delegate.h"

// Button class that can display a flat edge, likely when paired with a sibling
// button. Visibility is intentionally managed directly on the view rather than
// synced from a bound ActionItem's visible state.
class TabStripFlatEdgeButton : public views::LabelButton,
                               public views::MaskedTargeterDelegate {
  METADATA_HEADER(TabStripFlatEdgeButton, views::LabelButton)
 public:
  enum class FlatEdge {
    kNone,
    kTop,
    kLeft,
    kBottom,
    kRight,
  };
  TabStripFlatEdgeButton();
  ~TabStripFlatEdgeButton() override;

  // views::LabelButton:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override;
  // Syncs enabled state, tooltip, label text, and icon from the bound
  // ActionItem, but intentionally leaves visibility caller-managed so shared
  // ActionItem visibility changes do not override view-local state.
  std::unique_ptr<views::ActionViewInterface> GetActionViewInterface() override;
  void OnPaintBackground(gfx::Canvas* canvas) override;
  void OnThemeChanged() override;

  // views::MaskedTargeterDelegate:
  bool GetHitTestMask(SkPath* mask) const override;

  void SetFlatEdge(FlatEdge flat_edge);
  void SetCornerRadius(float corner_radius);
  void SetButtonSize(int button_size);
  void SetIconSize(int icon_size);
  void UpdateIcon(const ui::ImageModel& icon_image);
  void SetInsets(const gfx::Insets& insets);
  void SetOuterInsets(const gfx::Insets& outer_insets);
  void SetExtendHitTestToTop(bool extend_hit_test_to_top);
  void SetIconOpacity(float opacity);
  void SetPaintTransparent(bool paint_transparent);

  void SetForegroundFrameActiveColorId(ui::ColorId color_id);
  void SetForegroundFrameInactiveColorId(ui::ColorId color_id);
  void SetBackgroundFrameActiveColorId(ui::ColorId color_id);
  void SetBackgroundFrameInactiveColorId(ui::ColorId color_id);
  ui::ColorId GetBackgroundColor() const;

  void SetExpansionFactor(float factor);
  float GetExpansionFactor() const { return expansion_factor_; }

  void SetExpansionOrientation(views::LayoutOrientation orientation);

  void SetFlatEdgeFactor(float factor);
  float GetFlatEdgeFactor() const { return flat_edge_factor_; }

  void SetShouldShowLabel(bool show_label);

  // Sets the text that will be displayed when the label is shown.
  void SetLabelText(const std::u16string& text);

  base::CallbackListSubscription RegisterWillInvokeActionCallback(
      base::RepeatingClosure callback);
  void NotifyWillInvokeAction();

  FlatEdge flat_edge_for_testing() const { return flat_edge_; }
  gfx::RoundedCornersF GetButtonCornerRadiiForTesting() const {
    return GetButtonCornerRadii();
  }
  bool paint_transparent_for_testing() const { return paint_transparent_; }
  ui::ColorId foreground_frame_active_color_id_for_testing() const {
    return foreground_frame_active_color_id_;
  }
  ui::ColorId foreground_frame_inactive_color_id_for_testing() const {
    return foreground_frame_inactive_color_id_;
  }
  ui::ColorId background_frame_active_color_id_for_testing() const {
    return background_frame_active_color_id_;
  }
  ui::ColorId background_frame_inactive_color_id_for_testing() const {
    return background_frame_inactive_color_id_;
  }

 protected:
  // Returns whether the containing browser frame is in condensed mode (e.g.,
  // maximized or fullscreen), in which top-edge Fitts' law hit-testing applies.
  virtual bool IsFrameCondensed() const;

 private:
  // views::View:
  void AddedToWidget() override;
  void RemovedFromWidget() override;
  void OnBoundsChanged(const gfx::Rect& previous_bounds) override;

  ui::ColorId GetForegroundColor() const;
  gfx::Rect GetButtonBounds() const;
  SkRRect GetButtonShape() const;
  gfx::RoundedCornersF GetButtonCornerRadii() const;

  void UpdateBorder();
  // Updates the label visibility and padding based on whether it should be
  // shown.
  void UpdateLabel(bool should_show);
  void UpdateLabelColor();
  void UpdateHighlightPathAndInkDrop();

  // Whether the label should be shown, if there is space.
  bool should_show_label_ = false;
  std::u16string label_text_;
  std::optional<int> button_size_;
  int icon_size_ = 0;
  float expansion_factor_ = 1.0f;
  views::LayoutOrientation expansion_orientation_ =
      views::LayoutOrientation::kHorizontal;
  float flat_edge_factor_ = 1.0f;
  FlatEdge flat_edge_ = FlatEdge::kNone;
  std::optional<float> corner_radius_;
  gfx::Insets internal_insets_;
  gfx::Insets outer_insets_;
  bool extend_hit_test_to_top_ = false;
  bool paint_transparent_ = false;
  ui::ColorId foreground_frame_active_color_id_;
  ui::ColorId foreground_frame_inactive_color_id_;
  ui::ColorId background_frame_active_color_id_;
  ui::ColorId background_frame_inactive_color_id_;
  base::CallbackListSubscription paint_as_active_subscription_;

  base::RepeatingClosureList will_invoke_action_callback_list_;
};

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_SHARED_TAB_STRIP_FLAT_EDGE_BUTTON_H_
