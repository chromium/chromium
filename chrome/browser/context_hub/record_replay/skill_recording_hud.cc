// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_hub/record_replay/skill_recording_hud.h"

#include <algorithm>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "chrome/browser/context_hub/record_replay/skill_recording_hud_view.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/color/color_id.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace context_hub {
namespace {

class HudBubbleDelegate : public views::BubbleDialogDelegate {
 public:
  explicit HudBubbleDelegate(views::View* anchor_view)
      : views::BubbleDialogDelegate(anchor_view,
                                    views::BubbleBorder::NONE,
                                    views::BubbleBorder::DIALOG_SHADOW) {
    // Full pill corner radius for the 48px-tall floating HUD (36px Done button
    // + 6px vertical margins on each side).
    static constexpr int kHudCornerRadius = 24;
    static constexpr int kVerticalMargin = 6;
    static constexpr int kLeftMargin = 8;
    static constexpr int kRightMargin = 12;

    SetBackgroundColor(ui::kColorSysSurface);
    SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));
    SetShowCloseButton(false);
    SetShowTitle(false);
    set_corner_radius(kHudCornerRadius);
    set_margins(gfx::Insets::TLBR(kVerticalMargin, kLeftMargin, kVerticalMargin,
                                  kRightMargin));
    set_close_on_deactivate(false);
    set_highlight_button_when_shown(false);
    set_focus_traversable_from_anchor_view(false);
    SetCanActivate(false);
    SetAccessibleWindowRole(ax::mojom::Role::kDialog);
    SetAccessibleTitle(u"Recording a skill");
  }
  HudBubbleDelegate(const HudBubbleDelegate&) = delete;
  HudBubbleDelegate& operator=(const HudBubbleDelegate&) = delete;
  ~HudBubbleDelegate() override = default;

  // views::BubbleDialogDelegate:
  gfx::Rect GetBubbleBounds() override {
    // Intentionally overlap the toolbar/omnibox above the viewport top edge so
    // the floating pill straddles the top of the page without obscuring page
    // content.
    constexpr int kViewportTopOverlap = 36;
    const int window_edge_margin =
        views::LayoutProvider::Get()->GetDistanceMetric(
            views::DISTANCE_RELATED_CONTROL_HORIZONTAL);

    views::View* anchor = GetAnchorView();
    if (!anchor || !anchor->GetWidget() || !GetWidget() ||
        !GetWidget()->GetContentsView()) {
      return gfx::Rect();
    }

    const gfx::Size size = GetWidget()->GetContentsView()->GetPreferredSize();
    const gfx::Rect anchor_bounds = GetAnchorRect();
    gfx::Rect clamp_bounds = anchor->GetWidget()->GetWindowBoundsInScreen();
    if (display::Screen* screen = display::Screen::Get()) {
      const gfx::Rect work_area =
          screen->GetDisplayMatching(clamp_bounds).work_area();
      if (!work_area.IsEmpty() && clamp_bounds.Intersects(work_area)) {
        clamp_bounds.Intersect(work_area);
      }
    }

    const gfx::Insets frame_insets = GetBubbleFrameView()
                                         ? GetBubbleFrameView()->GetInsets()
                                         : gfx::Insets();
    const int visible_width = size.width() - frame_insets.width();
    const int min_x =
        clamp_bounds.x() + window_edge_margin - frame_insets.left();
    const int max_x = std::max(
        min_x, clamp_bounds.right() - window_edge_margin -
                   (size.width() - frame_insets.right()));
    const int min_y =
        clamp_bounds.y() + window_edge_margin - frame_insets.top();
    const int max_y = std::max(
        min_y, clamp_bounds.bottom() - window_edge_margin -
                   (size.height() - frame_insets.bottom()));

    const int x = std::clamp(
        anchor_bounds.x() + (anchor_bounds.width() - visible_width) / 2 -
            frame_insets.left(),
        min_x, max_x);
    const int y =
        std::clamp(anchor_bounds.y() - kViewportTopOverlap - frame_insets.top(),
                   min_y, max_y);
    return gfx::Rect(x, y, size.width(), size.height());
  }
};

}  // namespace

// static
views::View* SkillRecordingHud::GetAnchorViewForBrowser(
    BrowserWindowInterface* browser) {
  BrowserElementsViews* browser_elements =
      browser ? BrowserElementsViews::From(browser) : nullptr;
  if (!browser_elements) {
    return nullptr;
  }
  if (views::View* multi_contents =
          browser_elements->GetView(kMultiContentsViewElementId)) {
    return multi_contents;
  }
  if (views::View* contents_container =
          browser_elements->GetView(kContentsContainerViewElementId)) {
    return contents_container;
  }
  return browser_elements->GetView(kBrowserViewElementId);
}

// static
std::unique_ptr<SkillRecordingHud> SkillRecordingHud::Create(
    views::View* anchor_view,
    base::RepeatingClosure on_done_clicked,
    SkillRecordingService* service,
    base::OnceCallback<void(SkillRecordingHud*)> on_closed) {
  CHECK(on_done_clicked);
  if (!anchor_view || !anchor_view->GetWidget() ||
      anchor_view->GetWidget()->IsClosed() ||
      !anchor_view->GetWidget()->GetNativeView()) {
    return nullptr;
  }

  auto hud_view = std::make_unique<SkillRecordingHudView>(
      std::move(on_done_clicked), service);
  SkillRecordingHudView* hud_view_ptr = hud_view.get();

  auto delegate = std::make_unique<HudBubbleDelegate>(anchor_view);
  delegate->SetContentsView(std::move(hud_view));

  views::Widget* initial_anchor_widget = anchor_view->GetWidget();
  std::unique_ptr<views::Widget> widget =
      views::BubbleDialogDelegate::CreateBubble(delegate.get());

  auto hud = base::WrapUnique(new SkillRecordingHud(
      std::move(delegate), std::move(widget), hud_view_ptr,
      initial_anchor_widget));
  if (on_closed) {
    // `base::Unretained(hud.get())` is safe because `hud` owns `widget_`,
    // which holds this callback and is destroyed inside `~SkillRecordingHud()`.
    hud->widget_->MakeCloseSynchronous(
        base::IgnoreArgs<views::Widget::ClosedReason>(
            base::BindOnce(std::move(on_closed), base::Unretained(hud.get()))));
  }
  return hud;
}

SkillRecordingHud::~SkillRecordingHud() {
  delegate_->SetAnchorView(nullptr);
}

void SkillRecordingHud::Show() {
  widget_->ShowInactive();
}

void SkillRecordingHud::Hide() {
  if (hud_view_) {
    hud_view_->Detach();
    hud_view_ = nullptr;
  }
  delegate_->SetAnchorView(nullptr);
  widget_->Hide();
}

views::View* SkillRecordingHud::anchor_view() {
  return delegate_->GetAnchorView();
}

const views::Widget* SkillRecordingHud::initial_anchor_widget() const {
  return initial_anchor_widget_.get();
}

SkillRecordingHud::SkillRecordingHud(
    std::unique_ptr<views::BubbleDialogDelegate> delegate,
    std::unique_ptr<views::Widget> widget,
    SkillRecordingHudView* hud_view,
    views::Widget* initial_anchor_widget)
    : delegate_(std::move(delegate)),
      widget_(std::move(widget)),
      hud_view_(hud_view),
      initial_anchor_widget_(
          CHECK_DEREF(initial_anchor_widget).GetWeakPtr()) {
  CHECK(delegate_);
  CHECK(widget_);
}

}  // namespace context_hub
