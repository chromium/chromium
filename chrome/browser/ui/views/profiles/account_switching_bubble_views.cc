// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/signin/account_switching_manager.h"
#include "chrome/browser/signin/account_switching_metrics.h"
#include "chrome/browser/ui/signin/account_preview_utils.h"
#include "chrome/browser/ui/signin/account_switching_bubble.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/grit/generated_resources.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_change_event.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/models/dialog_model_field.h"
#include "ui/base/models/image_model.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/ui_base_types.h"
#include "ui/color/color_id.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/text_constants.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/layout/flex_layout_types.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/style/typography.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

DEFINE_ELEMENT_IDENTIFIER_VALUE(kAccountSwitchingBubbleDescriptionElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleTargetAccountEmailElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleTargetAccountCountsElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(kAccountSwitchingBubbleFootnoteElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(kAccountSwitchingBubbleAcceptButtonElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(kAccountSwitchingBubbleDeclineButtonElementId);

namespace {

constexpr int kBubbleWidth = 392;
constexpr int kAvatarSize = 40;
constexpr int kAvatarToTextSpacing = 8;

int GetAvatarPillMessageId() {
  return switches::IsAccountPreviewSwitchingAccountNewProfileArm()
             ? IDS_AVATAR_BUTTON_CREATE_PROFILE
             : IDS_AVATAR_BUTTON_SWITCH_ACCOUNT;
}

int GetAcceptButtonMessageId() {
  return switches::IsAccountPreviewSwitchingAccountNewProfileArm()
             ? IDS_SIGNIN_DICE_WEB_INTERCEPT_BUBBLE_CREATE_PROFILE_BUTTON_LABEL
             : IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_ACCEPT_BUTTON_LABEL;
}

ui::ImageModel GetAccountAvatarImageModel(const AccountInfo& account) {
  if (std::optional<gfx::Image> avatar = account.GetAvatarImage();
      avatar.has_value() && !avatar->IsEmpty()) {
    return ui::ImageModel::FromImage(profiles::GetSizedAvatarIcon(
        *avatar, kAvatarSize, kAvatarSize, profiles::SHAPE_CIRCLE));
  }
  return ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled() ? kAccountCircleIcon
                                        : kUserAccountAvatarOldIcon,
      ui::kColorSysOnSurfaceSubtle, kAvatarSize);
}

std::unique_ptr<views::View> BuildTargetAccountRow(
    const AccountSwitchingBubbleData& bubble_data) {
  const AccountInfo& target_account = bubble_data.target_account;
  auto row = std::make_unique<views::View>();
  auto* layout = row->SetLayoutManager(std::make_unique<views::FlexLayout>());
  layout->SetOrientation(views::LayoutOrientation::kHorizontal)
      .SetCrossAxisAlignment(views::LayoutAlignment::kCenter);

  auto* avatar_view = row->AddChildView(std::make_unique<views::ImageView>(
      GetAccountAvatarImageModel(target_account)));
  avatar_view->SetImageSize(gfx::Size(kAvatarSize, kAvatarSize));
  avatar_view->SetProperty(views::kMarginsKey,
                           gfx::Insets::TLBR(0, 0, 0, kAvatarToTextSpacing));

  auto text_container = std::make_unique<views::BoxLayoutView>();
  text_container->SetOrientation(views::BoxLayout::Orientation::kVertical);
  text_container->SetCrossAxisAlignment(
      views::BoxLayout::CrossAxisAlignment::kStretch);
  text_container->SetProperty(
      views::kFlexBehaviorKey,
      views::FlexSpecification(views::LayoutOrientation::kHorizontal,
                               views::MinimumFlexSizeRule::kScaleToZero,
                               views::MaximumFlexSizeRule::kUnbounded,
                               /*adjust_height_for_width=*/true));

  auto* email_label =
      text_container->AddChildView(std::make_unique<views::Label>(
          base::UTF8ToUTF16(target_account.GetEmail()),
          views::style::CONTEXT_LABEL, views::style::STYLE_BODY_3_MEDIUM));
  email_label->SetEnabledColor(ui::kColorSysOnSurface);
  email_label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  email_label->SetElideBehavior(gfx::ELIDE_EMAIL);
  email_label->SetProperty(views::kElementIdentifierKey,
                           kAccountSwitchingBubbleTargetAccountEmailElementId);

  if (std::optional<std::u16string> counts_summary =
          signin::GetAccountPreviewAccountSwitchingCountsSummary(
              bubble_data.target_preference, bubble_data.target_counts);
      counts_summary.has_value()) {
    auto* counts_label =
        text_container->AddChildView(std::make_unique<views::Label>(
            *counts_summary, views::style::CONTEXT_LABEL,
            views::style::STYLE_BODY_3));
    counts_label->SetEnabledColor(ui::kColorSysOnSurfaceSubtle);
    counts_label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    counts_label->SetMultiLine(true);
    counts_label->SetProperty(
        views::kElementIdentifierKey,
        kAccountSwitchingBubbleTargetAccountCountsElementId);
  }

  row->AddChildView(std::move(text_container));
  return row;
}

std::unique_ptr<views::View> BuildFootnoteView(
    const AccountInfo& primary_account) {
  auto label = std::make_unique<views::Label>(
      l10n_util::GetStringFUTF16(IDS_ACCOUNT_SWITCHING_BUBBLE_FOOTER,
                                 base::UTF8ToUTF16(primary_account.GetEmail())),
      views::style::CONTEXT_BUBBLE_FOOTER, views::style::STYLE_SECONDARY);
  label->SetMultiLine(true);
  label->SetAllowCharacterBreak(true);
  label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  label->SetBackgroundColor(ui::kColorBubbleFooterBackground);
  label->SetProperty(views::kElementIdentifierKey,
                     kAccountSwitchingBubbleFootnoteElementId);
  return label;
}

class AccountSwitchingBubbleDelegate
    : public ui::DialogModelDelegate,
      public signin::IdentityManager::Observer {
 public:
  using ResultCallback =
      base::OnceCallback<void(signin::AccountSwitchingPromoResult)>;

  AccountSwitchingBubbleDelegate(signin::IdentityManager& identity_manager,
                                 AvatarToolbarButtonInterface& avatar_button,
                                 CoreAccountId primary_account_id,
                                 CoreAccountId target_account_id,
                                 base::ScopedClosureRunner keep_visible,
                                 ResultCallback result_callback)
      : primary_account_id_(std::move(primary_account_id)),
        target_account_id_(std::move(target_account_id)),
        keep_visible_(std::move(keep_visible)),
        result_callback_(std::move(result_callback)) {
    // Do not set `should_announce`: the anchored prompt dialog itself takes
    // focus and is announced by screen readers on open. Passing `std::nullopt`
    // for `accessibility_label` sets the accessible name to the pill text
    // ("Change account?" or "Create profile?") and preserves the
    // profile/account tooltip as the accessible description.
    clear_avatar_button_effects_ = avatar_button.SetExplicitButtonState(
        l10n_util::GetStringUTF16(GetAvatarPillMessageId()),
        /*accessibility_label=*/std::nullopt,
        base::IgnoreArgs<bool>(
            base::BindRepeating(&AccountSwitchingBubbleDelegate::OnPillPressed,
                                weak_ptr_factory_.GetWeakPtr())),
        /*should_announce=*/false);
    identity_manager_observation_.Observe(&identity_manager);
  }

  ~AccountSwitchingBubbleDelegate() override = default;

  void OnAccept() {
    NotifyResult(signin::AccountSwitchingPromoResult::kAccepted);
  }

  void OnDecline() {
    NotifyResult(signin::AccountSwitchingPromoResult::kDeclined);
  }

  void OnPillPressed() {
    dismissed_by_pill_ = true;
    if (CloseWidget()) {
      return;
    }
    RecordDismissReasonIfNeeded(views::Widget::ClosedReason::kUnspecified);
    NotifyResult(signin::AccountSwitchingPromoResult::kDismissed);
  }

  // Runs synchronously when the bubble widget closes via
  // `MakeCloseSynchronous()`. Static so `base::BindOnce()` does not cancel the
  // call when `delegate` is null, ensuring `on_close` still runs if
  // `Widget::CloseNow()` or direct native destruction destroys the delegate
  // first.
  static void OnWidgetClosed(
      base::WeakPtr<AccountSwitchingBubbleDelegate> delegate,
      views::Widget::ClosedCallback on_close,
      views::Widget::ClosedReason reason) {
    ResultCallback result_callback;
    signin::AccountSwitchingPromoResult result =
        signin::AccountSwitchingPromoResult::kIgnored;
    if (delegate) {
      delegate->identity_manager_observation_.Reset();
      delegate->clear_avatar_button_effects_.RunAndReset();
      delegate->keep_visible_.RunAndReset();
      // Record the dismiss reason and extract the result before invoking
      // `on_close`, which may synchronously destroy the widget and `delegate`.
      delegate->RecordDismissReasonIfNeeded(reason);
      result_callback = std::move(delegate->result_callback_);
      if (delegate->dismissed_by_pill_ ||
          reason == views::Widget::ClosedReason::kCloseButtonClicked ||
          reason == views::Widget::ClosedReason::kEscKeyPressed) {
        result = signin::AccountSwitchingPromoResult::kDismissed;
      }
    }
    if (on_close) {
      std::move(on_close).Run(reason);
    }
    if (result_callback) {
      std::move(result_callback).Run(result);
    }
  }

  void OnDialogDestroying() {
    identity_manager_observation_.Reset();
    clear_avatar_button_effects_.RunAndReset();
    keep_visible_.RunAndReset();
    RecordDismissReasonIfNeeded(views::Widget::ClosedReason::kUnspecified);
    NotifyResult(signin::AccountSwitchingPromoResult::kIgnored);
  }

  base::WeakPtr<AccountSwitchingBubbleDelegate> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override {
    if (event_details.GetEventTypeFor(signin::ConsentLevel::kSignin) !=
        signin::PrimaryAccountChangeEvent::Type::kNone) {
      CloseForInvalidation();
    }
  }

  void OnRefreshTokenRemovedForAccount(
      const CoreAccountId& account_id) override {
    if (IsObservedAccount(account_id)) {
      CloseForInvalidation();
    }
  }

  void OnErrorStateOfRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info,
      const GoogleServiceAuthError& error,
      signin_metrics::SourceForRefreshTokenOperation token_operation_source)
      override {
    if (error.IsPersistentError() &&
        IsObservedAccount(account_info.account_id)) {
      CloseForInvalidation();
    }
  }

  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override {
    identity_manager_observation_.Reset();
  }

 private:
  bool IsObservedAccount(const CoreAccountId& account_id) const {
    return account_id == primary_account_id_ ||
           account_id == target_account_id_;
  }

  signin::AccountSwitchingPromoBubbleDismissReason GetDismissReason(
      views::Widget::ClosedReason reason) const {
    using DismissReason = signin::AccountSwitchingPromoBubbleDismissReason;
    if (dismissed_by_pill_) {
      return DismissReason::kAvatarPill;
    }
    if (closed_for_invalidation_) {
      return DismissReason::kAccountInvalidated;
    }
    switch (reason) {
      case views::Widget::ClosedReason::kCloseButtonClicked:
        return DismissReason::kCloseButton;
      case views::Widget::ClosedReason::kEscKeyPressed:
        return DismissReason::kEscapeKey;
      case views::Widget::ClosedReason::kUnspecified:
        return DismissReason::kOther;
      case views::Widget::ClosedReason::kCancelButtonClicked:
      case views::Widget::ClosedReason::kAcceptButtonClicked:
      case views::Widget::ClosedReason::kLostFocus:
        // Accept and cancel set `outcome_recorded_` before closing, and
        // `DisableCloseOnDeactivate()` prevents focus-loss closure.
        NOTREACHED();
    }
  }

  void RecordDismissReasonIfNeeded(views::Widget::ClosedReason reason) {
    if (outcome_recorded_) {
      return;
    }
    outcome_recorded_ = true;
    signin::RecordAccountSwitchingPromoBubbleDismissReason(
        GetDismissReason(reason));
  }

  // Closes the bubble widget via `Widget::CloseWithReason()`, returning true if
  // a close was initiated. `this` may be destroyed before this returns if
  // `on_close` synchronously resets the widget.
  bool CloseWidget() {
    identity_manager_observation_.Reset();
    clear_avatar_button_effects_.RunAndReset();
    if (outcome_recorded_ || !dialog_model() || !dialog_model()->host()) {
      return false;
    }
    auto* host =
        static_cast<views::BubbleDialogModelHost*>(dialog_model()->host());
    views::Widget* widget = host->GetWidget();
    if (!widget || widget->IsClosed()) {
      return false;
    }
    // Close via `Widget::CloseWithReason()` rather than
    // `dialog_model()->host()->Close()` because
    // `BubbleDialogModelHost::Close()` resets `model_` synchronously while
    // `MakeCloseSynchronous()` + `DeleteSoon()` keeps the widget alive until
    // the next task, and accesses `this` after `GetWidget()->Close()` if
    // `on_close` destroys the widget synchronously.
    widget->CloseWithReason(views::Widget::ClosedReason::kUnspecified);
    return true;
  }

  void CloseForInvalidation() {
    closed_for_invalidation_ = true;
    CloseWidget();
  }

  void NotifyResult(signin::AccountSwitchingPromoResult result) {
    // Stop observing and collapse the avatar pill before invoking
    // `result_callback_` so synchronous account mutations or replacement
    // bubbles triggered by accepting the switch do not re-entrantly close the
    // dialog or observe stale pill state while the button callback is still
    // executing.
    outcome_recorded_ = true;
    identity_manager_observation_.Reset();
    clear_avatar_button_effects_.RunAndReset();
    if (result_callback_) {
      std::move(result_callback_).Run(result);
    }
  }

  const CoreAccountId primary_account_id_;
  const CoreAccountId target_account_id_;
  bool dismissed_by_pill_ = false;
  bool closed_for_invalidation_ = false;
  bool outcome_recorded_ = false;
  base::ScopedClosureRunner keep_visible_;
  base::ScopedClosureRunner clear_avatar_button_effects_;
  ResultCallback result_callback_;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
  base::WeakPtrFactory<AccountSwitchingBubbleDelegate> weak_ptr_factory_{this};
};

}  // namespace

std::unique_ptr<views::Widget> CreateAccountSwitchingBubble(
    signin::IdentityManager& identity_manager,
    AvatarToolbarButtonInterface& avatar_button,
    views::BubbleAnchor anchor,
    base::ScopedClosureRunner keep_visible,
    const AccountSwitchingBubbleData& bubble_data,
    base::OnceCallback<void(signin::AccountSwitchingPromoResult)>
        result_callback,
    views::Widget::ClosedCallback on_close) {
  CHECK(!anchor.IsNull());

  const AccountInfo& primary_account = bubble_data.primary_account;
  const AccountInfo& target_account = bubble_data.target_account;
  auto model_delegate = std::make_unique<AccountSwitchingBubbleDelegate>(
      identity_manager, avatar_button, primary_account.GetAccountId(),
      target_account.GetAccountId(), std::move(keep_visible),
      std::move(result_callback));
  auto* model_delegate_ptr = model_delegate.get();

  auto dialog_model =
      ui::DialogModel::Builder(std::move(model_delegate))
          .SetInternalName("AccountSwitchingBubbleViews")
          .SetTitle(signin::GetAccountPreviewAccountSwitchingBubbleTitle(
              bubble_data.target_preference))
          .OverrideShowCloseButton(true)
          .DisableCloseOnDeactivate()
          .AddParagraph(ui::DialogModelLabel(
                            signin::GetAccountPreviewAccountSwitchingBubbleBody(
                                bubble_data.target_preference))
                            .set_is_secondary(),
                        /*header=*/std::u16string(),
                        kAccountSwitchingBubbleDescriptionElementId)
          .AddCustomField(
              std::make_unique<views::BubbleDialogModelHost::CustomView>(
                  BuildTargetAccountRow(bubble_data),
                  views::BubbleDialogModelHost::FieldType::kText))
          .AddOkButton(base::BindOnce(&AccountSwitchingBubbleDelegate::OnAccept,
                                      base::Unretained(model_delegate_ptr)),
                       ui::DialogModel::Button::Params()
                           .SetLabel(l10n_util::GetStringUTF16(
                               GetAcceptButtonMessageId()))
                           .SetStyle(ui::ButtonStyle::kProminent)
                           .SetId(kAccountSwitchingBubbleAcceptButtonElementId))
          .AddCancelButton(
              base::BindOnce(&AccountSwitchingBubbleDelegate::OnDecline,
                             base::Unretained(model_delegate_ptr)),
              ui::DialogModel::Button::Params()
                  .SetLabel(l10n_util::GetStringUTF16(
                      IDS_ACCOUNT_SWITCHING_BUBBLE_CANCEL_BUTTON_LABEL))
                  .SetStyle(ui::ButtonStyle::kTonal)
                  .SetId(kAccountSwitchingBubbleDeclineButtonElementId))
          // Do not register `SetCloseActionCallback`, as
          // `DialogDelegate::WindowWillClose()` invokes it on any
          // `Widget::Close()` (including programmatic
          // `ClosedReason::kUnspecified`). `OnWidgetClosed()` handles all
          // `Widget::Close()` closures synchronously via
          // `MakeCloseSynchronous()`, while `SetDialogDestroyingCallback()`
          // remains an idempotent fallback if the widget is destroyed directly
          // without `Close()`.
          .SetDialogDestroyingCallback(base::BindOnce(
              &AccountSwitchingBubbleDelegate::OnDialogDestroying,
              base::Unretained(model_delegate_ptr)))
          .Build();

  auto bubble_delegate = std::make_unique<views::BubbleDialogModelHost>(
      std::move(dialog_model), anchor, views::BubbleBorder::TOP_RIGHT);
  // Snap `kBubbleWidth` up front to match `BubbleFrameView`'s dialog-width
  // snapping so `DialogClientView` measures multi-line content at the same
  // width it is laid out at.
  bubble_delegate->set_fixed_width(
      views::LayoutProvider::Get()->GetSnappedDialogWidth(kBubbleWidth));
  bubble_delegate->SetFootnoteView(BuildFootnoteView(primary_account));
  return views::BubbleDialogDelegate::CreateBubble(
      bubble_delegate.release(),
      base::BindOnce(&AccountSwitchingBubbleDelegate::OnWidgetClosed,
                     model_delegate_ptr->GetWeakPtr(), std::move(on_close)));
}
