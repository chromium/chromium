// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/login/ui/pin_status_message_view.h"

#include <memory>
#include <string>
#include <string_view>

#include "ash/strings/grit/ash_strings.h"
#include "ash/style/ash_color_id.h"
#include "base/i18n/time_formatting.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/layout/box_layout.h"

namespace ash {

namespace {

constexpr int kVerticalBorderDp = 20;
constexpr int kHorizontalBorderDp = 0;
constexpr int kWidthDp = 320;
constexpr int kHeightDp = 120;
constexpr int kDeltaDp = 0;
// The time interval to refresh the pin delay message.
constexpr base::TimeDelta kRefreshInterval = base::Milliseconds(200);

bool TimeDurationFormat(base::TimeDelta time, std::u16string* out) {
  if (!time.is_positive()) {
    return false;
  }
  // Shows "x hours, y minutes" when the time is more than an hour, otherwise
  // shows "x minutes, y seconds".
  if (time.InHours() >= 1) {
    return base::TimeDurationFormat(
        time, base::DurationFormatWidth::DURATION_WIDTH_WIDE, out);
  } else {
    return base::TimeDurationCompactFormatWithSeconds(
        time, base::DurationFormatWidth::DURATION_WIDTH_WIDE, out);
  }
}
}  // namespace

PinStatusMessageView::TestApi::TestApi(PinStatusMessageView* view)
    : view_(view) {}

PinStatusMessageView::TestApi::~TestApi() = default;

std::u16string_view PinStatusMessageView::TestApi::GetPinStatusMessageContent()
    const {
  return view_->message_->GetText();
}

PinStatusMessageView::PinStatusMessageView(OnPinUnlock on_pin_unlock)
    : on_pin_unlock_(on_pin_unlock) {
  SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical,
      gfx::Insets::VH(kVerticalBorderDp, kHorizontalBorderDp)));
  SetPaintToLayer();
  layer()->SetFillsBoundsOpaquely(false);
  SetPreferredSize(gfx::Size(kWidthDp, kHeightDp));

  message_ = new views::Label(std::u16string(), views::style::CONTEXT_LABEL,
                              views::style::STYLE_PRIMARY);
  message_->SetFontList(gfx::FontList().Derive(kDeltaDp, gfx::Font::NORMAL,
                                               gfx::Font::Weight::NORMAL));
  message_->SetSubpixelRenderingEnabled(false);
  message_->SetAutoColorReadabilityEnabled(false);
  message_->SetMultiLine(true);
  message_->SetEnabledColor(kColorAshTextColorPrimary);
  message_->SetFocusBehavior(FocusBehavior::ACCESSIBLE_ONLY);
  message_->GetViewAccessibility().SetName(
      std::u16string(), ax::mojom::NameFrom::kAttributeExplicitlyEmpty);
  AddChildViewRaw(message_.get());
}

PinStatusMessageView::~PinStatusMessageView() {
  message_ = nullptr;
}

void PinStatusMessageView::SetPinInfo(const AccountId& user,
                                      base::Time available_at,
                                      bool is_pin_only) {
  user_ = user;
  available_at_ = available_at;
  is_pin_only_ = is_pin_only;
  // Only the message is updated here, even if the PIN is already available
  // again. This is called while the auth UI is being laid out, and
  // `on_pin_unlock_` starts another auth layout, which must not happen in the
  // middle of the first one. `UpdateUI()` reports it on the next timer tick.
  UpdateMessage();
  if (!timer_.IsRunning()) {
    timer_.Start(FROM_HERE, kRefreshInterval, this,
                 &PinStatusMessageView::UpdateUI, base::TimeTicks::Now());
  }
}

void PinStatusMessageView::UpdateUI() {
  UpdateMessage();
  if (base::Time::Now() < available_at_) {
    return;
  }
  // The PIN is available again. Run the callback last: it can lead back to
  // `SetPinInfo()`.
  timer_.Stop();
  on_pin_unlock_.Run(user_);
}

void PinStatusMessageView::UpdateMessage() {
  const base::TimeDelta time_left = available_at_ - base::Time::Now();
  if (!time_left.is_positive()) {
    message_->SetText(std::u16string());
    return;
  }
  std::u16string time_left_message;
  if (TimeDurationFormat(time_left, &time_left_message)) {
    std::u16string message_warning = l10n_util::GetStringFUTF16(
        is_pin_only_ ? IDS_ASH_LOGIN_POD_PIN_LOCKED_NO_PASSWORD_WARNING
                     : IDS_ASH_LOGIN_POD_PIN_LOCKED_WARNING,
        time_left_message);
    if (is_pin_only_) {
      base::StrAppend(
          &message_warning,
          {u"\n\n", l10n_util::GetStringUTF16(
                        IDS_ASH_LOGIN_POD_PIN_LOCKED_RECOVERY_PROMPT)});
    }
    message_->SetText(message_warning);
  }
}

void PinStatusMessageView::RequestFocus() {
  message_->RequestFocus();
}

}  // namespace ash
