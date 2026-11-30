// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/ttc/ttc_confirmation_view.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/views/ttc/ttc_view_delegate.h"
#include "chrome/grit/generated_resources.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/color/color_id.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/border.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace ttc {

namespace {

constexpr float kHighlightCornerRadius = 8.0f;

}  // namespace

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(TtcConfirmationView, kYesButtonElementId);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(TtcConfirmationView, kNoButtonElementId);

TtcConfirmationView::TtcConfirmationView(views::View& anchor_view,
                                         TtcViewDelegate& delegate,
                                         const gfx::Rect& target_bounds)
    : anchor_view_(anchor_view),
      delegate_(delegate),
      target_bounds_(target_bounds) {}

TtcConfirmationView::~TtcConfirmationView() = default;

bool TtcConfirmationView::Show() {
  CHECK(!shown_);
  shown_ = true;

  const std::optional<gfx::Rect> bounds = ComputeHighlightScreenBounds();
  if (!bounds) {
    delegate_->AnswerHotlConfirmationAsync(/*approved=*/false);
    return false;
  }

  gfx::NativeView parent = anchor_view_->GetWidget()->GetNativeView();

  views::Widget::InitParams highlight_params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_POPUP);
  highlight_params.opacity =
      views::Widget::InitParams::WindowOpacity::kTranslucent;
  highlight_params.shadow_type = views::Widget::InitParams::ShadowType::kNone;
  highlight_params.accept_events = false;
  highlight_params.activatable = views::Widget::InitParams::Activatable::kNo;
  highlight_params.parent = parent;
  highlight_params.bounds = *bounds;
  highlight_params.name = "TtcConfirmationHighlight";
  highlight_widget_ =
      std::make_unique<views::Widget>(std::move(highlight_params));
  auto outline = std::make_unique<views::View>();
  outline->SetCanProcessEventsWithinSubtree(false);
  outline->SetBorder(views::CreateRoundedRectBorder(
      kHighlightThickness, kHighlightCornerRadius, ui::kColorSysPrimary));
  highlight_widget_->SetContentsView(std::move(outline));
  highlight_widget_->SetVisibilityChangedAnimationsEnabled(false);
  highlight_widget_->ShowInactive();

  std::unique_ptr<ui::DialogModel> model =
      ui::DialogModel::Builder()
          .SetInternalName("TtcConfirmationBubble")
          .SetIsAlertDialog()
          .SetAccessibleTitle(
              l10n_util::GetStringUTF16(IDS_TTC_ENTRYPOINT_LABEL))
          .AddOkButton(
              base::DoNothing(),
              ui::DialogModel::Button::Params()
                  .SetLabel(l10n_util::GetStringUTF16(IDS_TTC_CONFIRMATION_YES))
                  .SetId(kYesButtonElementId))
          .AddCancelButton(
              base::DoNothing(),
              ui::DialogModel::Button::Params()
                  .SetLabel(l10n_util::GetStringUTF16(IDS_TTC_CONFIRMATION_NO))
                  .SetId(kNoButtonElementId))
          // A stray Enter key press meant for the page must never approve.
          .OverrideDefaultButton(ui::mojom::DialogButton::kCancel)
          .OverrideShowCloseButton(false)
          .SetEnableInputProtection(true)
          .DisableCloseOnDeactivate()
          .Build();

  bubble_delegate_ = std::make_unique<views::BubbleDialogModelHost>(
      std::move(model), views::BubbleAnchor(), views::BubbleBorder::TOP_LEFT,
      /*autosize=*/true, /*owned_by_widget=*/false);
  bubble_delegate_->set_fixed_width(0);
  bubble_delegate_->set_adjust_if_offscreen(true);
  bubble_delegate_->SetAnchorWidget(anchor_view_->GetWidget());
  bubble_delegate_->SetAnchorRect(*bounds);
  bubble_widget_ = views::BubbleDialogDelegate::CreateBubble(
      bubble_delegate_.get(),
      base::BindOnce(&TtcConfirmationView::OnBubbleClosed,
                     weak_factory_.GetWeakPtr()));
  // Show inactive so the bubble never steals focus from the page.
  // TODO(b/591098838): Review keyboard accessibility (e.g. F6 pane rotation)
  // for this inactive rect-anchored bubble.
  bubble_widget_->ShowInactive();
  return true;
}

std::optional<gfx::Rect> TtcConfirmationView::ComputeHighlightScreenBounds()
    const {
  const views::Widget* widget = anchor_view_->GetWidget();
  if (!widget || !widget->IsVisible() || widget->IsMinimized() ||
      widget->IsClosed() || !anchor_view_->IsDrawn()) {
    return std::nullopt;
  }
  const gfx::Rect page_bounds = anchor_view_->GetBoundsInScreen();
  gfx::Rect screen_bounds = target_bounds_;
  views::View::ConvertRectToScreen(&anchor_view_.get(), &screen_bounds);
  // A target outside the visible page fails closed instead of outlining chrome.
  if (!page_bounds.Intersects(screen_bounds)) {
    return std::nullopt;
  }
  screen_bounds.Outset(kHighlightThickness);
  screen_bounds.Intersect(page_bounds);
  return screen_bounds;
}

void TtcConfirmationView::OnBubbleClosed(views::Widget::ClosedReason reason) {
  // `CreateBubble()` leaves deleting the closed widget to this callback, while
  // `bubble_delegate_` stays alive until destruction.
  bubble_widget_.reset();
  highlight_widget_.reset();
  delegate_->AnswerHotlConfirmationAsync(
      reason == views::Widget::ClosedReason::kAcceptButtonClicked);
}

}  // namespace ttc
