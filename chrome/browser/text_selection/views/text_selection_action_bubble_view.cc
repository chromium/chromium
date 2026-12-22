// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/views/text_selection_action_bubble_view.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ref.h"
#include "base/numerics/clamped_math.h"
#include "base/scoped_observation.h"
#include "build/build_config.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/ui_base_types.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/outsets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget_observer.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace text_selection {
namespace {

constexpr int kFlipBottomMarginDip = 64;

class TextSelectionActionBubbleContentsView : public views::View {
  METADATA_HEADER(TextSelectionActionBubbleContentsView, views::View)

 public:
  TextSelectionActionBubbleContentsView(const std::u16string& pill_label,
                                        const std::u16string& accessible_name,
                                        std::optional<int> max_button_width,
                                        base::RepeatingClosure on_pressed) {
    SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal));

    auto button = std::make_unique<views::MdTextButton>(std::move(on_pressed),
                                                        pill_label);
    button->SetProperty(views::kElementIdentifierKey,
                        TextSelectionActionBubbleView::kActionButtonElementId);
    button->SetStyle(ui::ButtonStyle::kText);
    button->SetRequestFocusOnPress(false);
    button->SetFocusBehavior(views::View::FocusBehavior::NEVER);
    if (max_button_width.has_value()) {
      button->SetMaxSize(gfx::Size(*max_button_width, 0));
    }
    if (!accessible_name.empty()) {
      button->GetViewAccessibility().SetName(accessible_name);
    }
    AddChildView(std::move(button));
  }
};

BEGIN_METADATA(TextSelectionActionBubbleContentsView)
END_METADATA

gfx::Rect ComputeClampBounds(gfx::NativeView parent_window,
                             const gfx::Rect& anchor_rect,
                             const gfx::Rect& container_bounds) {
  gfx::Rect work_area;
  if (display::Screen* screen = display::Screen::Get()) {
#if BUILDFLAG(IS_OZONE)
    // On Ozone/Wayland platforms without global screen coordinates,
    // `anchor_rect` and `container_bounds` are window-relative; resolve the
    // hosting display from `parent_window` and normalize its origin to (0, 0)
    // to match `BubbleFrameView::GetDefaultAvailableScreenBounds()`.
    if (ui::OzonePlatform::IsInitialized() &&
        !ui::OzonePlatform::GetInstance()
             ->GetPlatformProperties()
             .supports_global_screen_coordinates) {
      work_area =
          parent_window
              ? screen->GetDisplayNearestView(parent_window).work_area()
              : screen->GetDisplayNearestPoint(anchor_rect.CenterPoint())
                    .work_area();
      work_area.set_origin(gfx::Point(0, 0));
    } else
#endif
    {
      work_area =
          screen->GetDisplayNearestPoint(anchor_rect.CenterPoint()).work_area();
    }
  }
  if (!container_bounds.IsEmpty() && !work_area.IsEmpty()) {
    gfx::Rect intersection = gfx::IntersectRects(container_bounds, work_area);
    if (!intersection.IsEmpty()) {
      return intersection;
    }
    return container_bounds;
  }
  return !container_bounds.IsEmpty() ? container_bounds : work_area;
}

}  // namespace

// Observes the parent browser widget separately from `BubbleDialogDelegate` so
// `BubbleDialogDelegate`'s deprecated `OnWidgetBoundsChanged` and
// `OnWidgetDestroying` virtuals (which receive events from the bubble's own
// widget) never collide with parent-window dismissal.
class TextSelectionActionBubbleView::ParentWidgetObserver
    : public views::WidgetObserver {
 public:
  ParentWidgetObserver(TextSelectionActionBubbleView& owner,
                       views::Widget& parent_widget)
      : owner_(owner),
        initial_bounds_(parent_widget.GetWindowBoundsInScreen()) {
    observation_.Observe(&parent_widget);
  }

  ParentWidgetObserver(const ParentWidgetObserver&) = delete;
  ParentWidgetObserver& operator=(const ParentWidgetObserver&) = delete;
  ~ParentWidgetObserver() override = default;

  // views::WidgetObserver:
  void OnWidgetBoundsChanged(views::Widget* widget,
                             const gfx::Rect& new_bounds) override {
    if (new_bounds != initial_bounds_) {
      observation_.Reset();
      TextSelectionActionBubbleView& owner = *owner_;
      owner.CloseWidget(views::Widget::ClosedReason::kUnspecified);
    }
  }

  void OnWidgetClosing(views::Widget* widget) override {
    observation_.Reset();
    TextSelectionActionBubbleView& owner = *owner_;
    owner.CloseWidget(views::Widget::ClosedReason::kUnspecified);
  }

  void OnWidgetDestroying(views::Widget* widget) override {
    observation_.Reset();
    TextSelectionActionBubbleView& owner = *owner_;
    owner.CloseWidget(views::Widget::ClosedReason::kUnspecified);
  }

 private:
  const raw_ref<TextSelectionActionBubbleView> owner_;
  const gfx::Rect initial_bounds_;
  base::ScopedObservation<views::Widget, views::WidgetObserver> observation_{
      this};
};

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(TextSelectionActionBubbleView,
                                      kActionButtonElementId);

// static
views::ScopedWidget TextSelectionActionBubbleView::CreateWidget(
    gfx::NativeView parent_window,
    const gfx::Rect& anchor_rect_in_screen,
    const gfx::Rect& container_bounds_in_screen,
    const std::u16string& pill_label,
    const std::u16string& accessible_name,
    base::OnceClosure on_action_clicked,
    views::ScopedWidget::OnCloseCallback on_widget_closed) {
  if (!parent_window || anchor_rect_in_screen.IsEmpty() || pill_label.empty()) {
    return views::ScopedWidget();
  }
  views::Widget* parent_widget =
      views::Widget::GetTopLevelWidgetForNativeView(parent_window);
  if (!parent_widget || parent_widget->IsClosed()) {
    return views::ScopedWidget();
  }

  auto bubble = base::WrapUnique(new TextSelectionActionBubbleView(
      parent_window, *parent_widget, anchor_rect_in_screen,
      container_bounds_in_screen, pill_label, accessible_name,
      std::move(on_action_clicked)));
  return views::BubbleDialogDelegate::CreateScopedBubble(
      std::move(bubble), std::move(on_widget_closed));
}

TextSelectionActionBubbleView::TextSelectionActionBubbleView(
    gfx::NativeView parent_window,
    views::Widget& parent_widget,
    const gfx::Rect& anchor_rect_in_screen,
    const gfx::Rect& container_bounds_in_screen,
    const std::u16string& pill_label,
    const std::u16string& accessible_name,
    base::OnceClosure on_action_clicked)
    : BubbleDialogDelegate(),
      original_anchor_rect_(anchor_rect_in_screen),
      container_bounds_(container_bounds_in_screen),
      on_action_clicked_(std::move(on_action_clicked)) {
  SetAutosize(true);
  SetCanActivate(false);
  SetShowCloseButton(false);
  SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));
  // Use `Role::kDialog` (not `kAlertDialog` or `kNone`): `ui::IsAlert(kDialog)`
  // is false, so showing the non-activating visual pill does not fire an
  // `ax::mojom::Event::kAlert` interruption during selection narration, while
  // keeping `SetAccessibleTitle` valid for `AXNodeData::SetName()` DCHECKs.
  // Assistive-technology users access the same action via the context menu.
  SetAccessibleTitle(accessible_name.empty() ? pill_label : accessible_name);
  SetAccessibleWindowRole(ax::mojom::Role::kDialog);
  set_close_on_deactivate(false);
  set_frame_margins({.contents = gfx::Insets(0)});
  set_adjust_if_offscreen(false);

  set_parent_window(parent_window);
  // Observe `parent_widget` before `SetAnchorWidget` so parent moves/closes
  // dismiss the bubble cleanly before `AnchorWidgetObserver` repositions it.
  parent_widget_observer_ =
      std::make_unique<ParentWidgetObserver>(*this, parent_widget);
  SetAnchorWidget(&parent_widget);

  const gfx::Rect clamp_bounds = ComputeClampBounds(
      parent_window, original_anchor_rect_, container_bounds_);
  const views::BubbleBorder::Shadow shadow = GetShadow();
  const int horizontal_border_insets =
      views::BubbleBorder(views::BubbleBorder::TOP_LEFT, shadow)
          .GetInsets()
          .width();
  std::optional<int> max_button_width;
  if (!clamp_bounds.IsEmpty()) {
    max_button_width =
        std::max(1, static_cast<int>(base::ClampSub(clamp_bounds.width(),
                                                    horizontal_border_insets)));
  }

  SetContentsView(std::make_unique<TextSelectionActionBubbleContentsView>(
      pill_label, accessible_name, max_button_width,
      base::BindRepeating(&TextSelectionActionBubbleView::OnActionButtonPressed,
                          base::Unretained(this))));

  views::LayoutProvider* layout_provider = views::LayoutProvider::Get();
  const int anchor_vertical_gap = layout_provider->GetDistanceMetric(
      views::DISTANCE_RELATED_CONTROL_VERTICAL);
  const gfx::Size contents_size = GetContentsView()->GetPreferredSize();
  set_corner_radius(layout_provider->GetCornerRadiusMetric(
      views::ShapeContextTokens::kButtonRadius, contents_size));

  gfx::Rect adjusted_anchor = original_anchor_rect_;
  adjusted_anchor.Outset(gfx::Outsets::VH(anchor_vertical_gap, 0));

  // Evaluate exact candidate bounds through `BubbleBorder::GetBounds` so
  // platform shadow insets (`NO_SHADOW` on macOS/non-composited Aura) and
  // shadow-overlap offsets match the rendered bubble identically.
  const gfx::Rect below_bounds =
      views::BubbleBorder(views::BubbleBorder::TOP_LEFT, shadow)
          .GetBounds(adjusted_anchor, contents_size);
  const gfx::Rect above_bounds =
      views::BubbleBorder(views::BubbleBorder::BOTTOM_LEFT, shadow)
          .GetBounds(adjusted_anchor, contents_size);
  const bool near_or_past_bottom =
      !clamp_bounds.IsEmpty() &&
      (base::ClampSub(clamp_bounds.bottom(), original_anchor_rect_.bottom()) <
           kFlipBottomMarginDip ||
       below_bounds.bottom() > clamp_bounds.bottom());
  const bool fits_above =
      clamp_bounds.IsEmpty() || above_bounds.y() >= clamp_bounds.y();

  SetArrowWithoutResizing((near_or_past_bottom && fits_above)
                              ? views::BubbleBorder::BOTTOM_LEFT
                              : views::BubbleBorder::TOP_LEFT);
  SetAnchorRect(adjusted_anchor);
}

TextSelectionActionBubbleView::~TextSelectionActionBubbleView() = default;

gfx::Rect TextSelectionActionBubbleView::GetBubbleBounds() {
  gfx::Rect bounds = views::BubbleDialogDelegate::GetBubbleBounds();
  const gfx::Rect clamp_bounds = ComputeClampBounds(
      parent_window(), original_anchor_rect_, container_bounds_);
  if (clamp_bounds.IsEmpty()) {
    return bounds;
  }
  const int max_x = std::max(
      clamp_bounds.x(),
      static_cast<int>(base::ClampSub(clamp_bounds.right(), bounds.width())));
  const int max_y = std::max(
      clamp_bounds.y(),
      static_cast<int>(base::ClampSub(clamp_bounds.bottom(), bounds.height())));
  bounds.set_x(std::clamp(bounds.x(), clamp_bounds.x(), max_x));
  bounds.set_y(std::clamp(bounds.y(), clamp_bounds.y(), max_y));
  return bounds;
}

void TextSelectionActionBubbleView::OnBubbleWidgetClosing() {
  BubbleDialogDelegate::OnBubbleWidgetClosing();
  closing_ = true;
  parent_widget_observer_.reset();
  SetAnchorWidget(nullptr);
  on_action_clicked_.Reset();
}

void TextSelectionActionBubbleView::CloseWidget(
    views::Widget::ClosedReason reason) {
  if (views::Widget* widget = GetWidget(); widget && !widget->IsClosed()) {
    widget->CloseWithReason(reason);
  }
}

void TextSelectionActionBubbleView::OnActionButtonPressed() {
  if (closing_) {
    return;
  }
  closing_ = true;
  base::OnceClosure callback = std::move(on_action_clicked_);
  CloseWidget(views::Widget::ClosedReason::kAcceptButtonClicked);
  if (callback) {
    std::move(callback).Run();
  }
}

}  // namespace text_selection
