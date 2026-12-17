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
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "cc/paint/paint_flags.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/account_switching_metrics.h"
#include "chrome/browser/ui/profiles/profile_colors_util.h"
#include "chrome/browser/ui/signin/account_switching_confirmation_bubble.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_change_event.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "third_party/skia/include/core/SkRect.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/dialog_model.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/style/typography.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_tracker.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingConfirmationBubbleIllustrationElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingConfirmationBubblePrimaryBodyElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingConfirmationBubbleSecondaryBodyElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingConfirmationBubbleActionButtonElementId);

namespace {

constexpr int kBubbleWidth = 392;
constexpr int kInProfileParagraphSpacing = 12;

// New-profile illustration canvas dimensions (in DIP) matching the Figma SVG
// (and existing `split_header.svg` asset).
constexpr int kNewProfileIllustrationSvgWidth = 322;
// Trims trailing empty bottom padding from the SVG (back window ends at y=102)
// so `BubbleFrameView`'s standard title top margin lands the title at the
// mock's vertical offset.
constexpr int kNewProfileIllustrationHeight = 108;

constexpr int kAvatarSize = 34;

// Default window highlight colors when profile theme colors are unset.
constexpr SkColor kDefaultNewProfileColor = SkColorSetRGB(0xD2, 0xE3, 0xFC);
constexpr SkColor kDefaultPreviousProfileColor =
    SkColorSetRGB(0xFA, 0xDE, 0x73);

std::optional<SkColor> GetProfileHighlightColor(const Profile& profile) {
  if (!g_browser_process || !g_browser_process->profile_manager()) {
    return std::nullopt;
  }
  const ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile.GetPath());
  if (!entry) {
    return std::nullopt;
  }
  std::optional<ProfileThemeColors> theme_colors =
      entry->GetProfileThemeColorsIfSet();
  return theme_colors
             ? std::make_optional(theme_colors->profile_highlight_color)
             : std::nullopt;
}

std::optional<SkColor> GetPreviousProfileHighlightColor(
    const Profile& current_profile,
    const GaiaId& previous_gaia_id) {
  if (previous_gaia_id.empty() || !g_browser_process ||
      !g_browser_process->profile_manager()) {
    return std::nullopt;
  }
  for (const ProfileAttributesEntry* entry :
       g_browser_process->profile_manager()
           ->GetProfileAttributesStorage()
           .GetAllProfilesAttributes()) {
    if (entry->GetPath() != current_profile.GetPath() &&
        entry->GetGAIAId() == previous_gaia_id) {
      std::optional<ProfileThemeColors> theme_colors =
          entry->GetProfileThemeColorsIfSet();
      return theme_colors
                 ? std::make_optional(theme_colors->profile_highlight_color)
                 : std::nullopt;
    }
  }
  return std::nullopt;
}

int GetConfirmationAvatarPillMessageId(
    switches::AccountPreviewSwitchingAccountDesktopArm arm) {
  switch (arm) {
    case switches::AccountPreviewSwitchingAccountDesktopArm::kInProfileSwitch:
      return IDS_AVATAR_BUTTON_ACCOUNT_SWITCHED;
    case switches::AccountPreviewSwitchingAccountDesktopArm::kNewProfile:
      return IDS_AVATAR_BUTTON_PROFILE_CREATED;
  }
}

void DrawCircularAvatar(gfx::Canvas* canvas,
                        const gfx::Image& avatar,
                        const gfx::Rect& dest_rect,
                        SkColor background_color,
                        const ui::ColorProvider& color_provider) {
  const int size = dest_rect.width();
  gfx::Image circular_avatar;
  if (!avatar.IsEmpty()) {
    circular_avatar = profiles::GetSizedAvatarIcon(avatar, size, size,
                                                   profiles::SHAPE_CIRCLE);
  } else {
    circular_avatar = profiles::GetPlaceholderAvatarIconWithColors(
        color_provider.GetColor(ui::kColorSysSurfaceVariant),
        color_provider.GetColor(ui::kColorSysOnSurfaceSubtle), size);
  }

  gfx::ScopedCanvas scoped_canvas(canvas);
  const SkPath clip_circle =
      SkPathBuilder().addOval(gfx::RectToSkRect(dest_rect)).detach();
  canvas->ClipPath(clip_circle, /*do_anti_alias=*/true);

  cc::PaintFlags bg_flags;
  bg_flags.setAntiAlias(true);
  bg_flags.setStyle(cc::PaintFlags::kFill_Style);
  bg_flags.setColor(background_color);
  canvas->DrawRect(dest_rect, bg_flags);

  canvas->DrawImageInt(circular_avatar.AsImageSkia(), dest_rect.x(),
                       dest_rect.y());
}

void DrawMiniProfileWindow(gfx::Canvas* canvas,
                           float x,
                           float y,
                           SkColor header_color,
                           SkColor body_color,
                           SkColor border_color,
                           const gfx::Image& avatar,
                           const ui::ColorProvider& color_provider) {
  constexpr float kWindowWidth = 96.f;
  constexpr float kWindowHeight = 72.f;
  constexpr float kCornerRadius = 4.f;
  const SkRect window_rect =
      SkRect::MakeXYWH(x, y, kWindowWidth, kWindowHeight);
  const SkRRect window_rrect =
      SkRRect::MakeRectXY(window_rect, kCornerRadius, kCornerRadius);

  {
    gfx::ScopedCanvas scoped(canvas);
    canvas->ClipPath(SkPathBuilder().addRRect(window_rrect).detach(),
                     /*do_anti_alias=*/true);

    cc::PaintFlags header_flags;
    header_flags.setAntiAlias(true);
    header_flags.setStyle(cc::PaintFlags::kFill_Style);
    header_flags.setColor(header_color);
    canvas->DrawRect(gfx::RectF(x, y, kWindowWidth, kWindowHeight),
                     header_flags);

    // Tab-notched window interior matching `split_header.svg`.
    const SkPath body_path = SkPathBuilder()
                                 .moveTo(x + 6.f, y + 7.f)
                                 .cubicTo(x + 6.f, y + 5.8954f, x + 6.8954f,
                                          y + 5.f, x + 8.f, y + 5.f)
                                 .lineTo(x + 21.f, y + 5.f)
                                 .cubicTo(x + 22.1046f, y + 5.f, x + 23.f,
                                          y + 5.8954f, x + 23.f, y + 7.f)
                                 .lineTo(x + 23.f, y + 7.8667f)
                                 .cubicTo(x + 23.f, y + 8.419f, x + 23.4477f,
                                          y + 8.8667f, x + 24.f, y + 8.8667f)
                                 .lineTo(x + kWindowWidth, y + 8.8667f)
                                 .lineTo(x + kWindowWidth, y + kWindowHeight)
                                 .lineTo(x, y + kWindowHeight)
                                 .lineTo(x, y + 8.8667f)
                                 .lineTo(x + 5.f, y + 8.8667f)
                                 .cubicTo(x + 5.5523f, y + 8.8667f, x + 6.f,
                                          y + 8.419f, x + 6.f, y + 7.8667f)
                                 .close()
                                 .detach();
    cc::PaintFlags body_flags;
    body_flags.setAntiAlias(true);
    body_flags.setStyle(cc::PaintFlags::kFill_Style);
    body_flags.setColor(body_color);
    canvas->DrawPath(body_path, body_flags);

    DrawCircularAvatar(
        canvas, avatar,
        gfx::Rect(static_cast<int>(x) + 31, static_cast<int>(y) + 22,
                  kAvatarSize, kAvatarSize),
        body_color, color_provider);
  }

  cc::PaintFlags border_flags;
  border_flags.setAntiAlias(true);
  border_flags.setStyle(cc::PaintFlags::kStroke_Style);
  border_flags.setStrokeWidth(2.f);
  border_flags.setColor(border_color);
  canvas->DrawRoundRect(gfx::RectF(x, y, kWindowWidth, kWindowHeight),
                        kCornerRadius, border_flags);
}

void DrawNewProfileIllustration(gfx::Canvas* canvas,
                                const gfx::Image& primary_avatar,
                                const gfx::Image& previous_avatar,
                                SkColor current_profile_color,
                                SkColor previous_profile_color,
                                const ui::ColorProvider& color_provider) {
  const bool is_dark =
      color_utils::IsDark(color_provider.GetColor(ui::kColorBubbleBackground));
  const SkColor window_body = is_dark ? gfx::kGoogleGrey800 : SK_ColorWHITE;
  const SkColor window_border =
      is_dark ? gfx::kGoogleGrey700 : SkColorSetRGB(0xF2, 0xF2, 0xF2);

  auto make_fill = [](SkColor color) {
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setStyle(cc::PaintFlags::kFill_Style);
    flags.setColor(color);
    return flags;
  };

  // Left confetti (new profile color).
  canvas->DrawCircle(gfx::PointF(54.5f, 91.5f), 4.5f,
                     make_fill(current_profile_color));
  const SkPath left_triangle =
      SkPathBuilder()
          .moveTo(46.5915f, 35.1764f)
          .lineTo(35.0818f, 39.9053f)
          .cubicTo(34.9346f, 39.9658f, 34.8058f, 40.064f, 34.7085f, 40.1901f)
          .cubicTo(34.6112f, 40.3161f, 34.5488f, 40.4656f, 34.5276f, 40.6234f)
          .cubicTo(34.5064f, 40.7812f, 34.527f, 40.9419f, 34.5875f, 41.0892f)
          .cubicTo(34.648f, 41.2365f, 34.7462f, 41.3652f, 34.8723f, 41.4626f)
          .lineTo(44.7221f, 49.0682f)
          .cubicTo(44.8482f, 49.1655f, 44.9976f, 49.2279f, 45.1554f, 49.2492f)
          .cubicTo(45.3132f, 49.2704f, 45.4738f, 49.2498f, 45.621f, 49.1893f)
          .cubicTo(45.7683f, 49.1288f, 45.897f, 49.0305f, 45.9943f, 48.9045f)
          .cubicTo(46.0916f, 48.7784f, 46.154f, 48.629f, 46.1752f, 48.4712f)
          .lineTo(47.835f, 36.1366f)
          .cubicTo(47.8562f, 35.9788f, 47.8355f, 35.8182f, 47.775f, 35.6709f)
          .cubicTo(47.7145f, 35.5236f, 47.6164f, 35.3948f, 47.4903f, 35.2975f)
          .cubicTo(47.3643f, 35.2002f, 47.2149f, 35.1378f, 47.0571f, 35.1165f)
          .cubicTo(46.8994f, 35.0953f, 46.7388f, 35.1159f, 46.5915f, 35.1764f)
          .close()
          .detach();
  canvas->DrawPath(left_triangle, make_fill(current_profile_color));

  // Right confetti (previous profile color).
  const SkPath right_capsule =
      SkPathBuilder()
          .moveTo(275.631f, 44.865f)
          .cubicTo(273.625f, 43.4271f, 273.165f, 40.6368f, 274.603f, 38.631f)
          .cubicTo(276.041f, 36.6252f, 278.831f, 36.1651f, 280.837f, 37.603f)
          .lineTo(288.099f, 42.809f)
          .cubicTo(290.105f, 44.2469f, 290.565f, 47.0372f, 289.127f, 49.0429f)
          .cubicTo(287.689f, 51.0487f, 284.899f, 51.5089f, 282.893f, 50.071f)
          .close()
          .detach();
  canvas->DrawPath(right_capsule, make_fill(previous_profile_color));

  const SkPath right_hexagon =
      SkPathBuilder()
          .moveTo(269.911f, 80.7277f)
          .cubicTo(270.156f, 80.4669f, 270.52f, 80.3562f, 270.868f, 80.4372f)
          .lineTo(274.126f, 81.1963f)
          .cubicTo(274.474f, 81.2774f, 274.753f, 81.5379f, 274.856f, 81.8798f)
          .lineTo(275.828f, 85.0809f)
          .cubicTo(275.932f, 85.4227f, 275.845f, 85.794f, 275.601f, 86.0548f)
          .lineTo(273.315f, 88.4968f)
          .cubicTo(273.07f, 88.7576f, 272.706f, 88.8683f, 272.358f, 88.7872f)
          .lineTo(269.1f, 88.0282f)
          .cubicTo(268.752f, 87.9471f, 268.474f, 87.6866f, 268.37f, 87.3447f)
          .lineTo(267.398f, 84.1436f)
          .cubicTo(267.294f, 83.8018f, 267.381f, 83.4305f, 267.625f, 83.1697f)
          .close()
          .detach();
  canvas->DrawPath(right_hexagon, make_fill(previous_profile_color));

  // Back-right window (previous profile).
  DrawMiniProfileWindow(canvas, /*x=*/149.f, /*y=*/30.f, previous_profile_color,
                        window_body, window_border, previous_avatar,
                        color_provider);
  // Front-left window (new profile).
  DrawMiniProfileWindow(canvas, /*x=*/76.f, /*y=*/18.f, current_profile_color,
                        window_body, window_border, primary_avatar,
                        color_provider);
}

class AccountSwitchingConfirmationIllustrationView : public views::View {
  METADATA_HEADER(AccountSwitchingConfirmationIllustrationView, views::View)

 public:
  AccountSwitchingConfirmationIllustrationView(
      gfx::Image primary_avatar,
      gfx::Image previous_avatar,
      std::optional<SkColor> current_profile_color,
      std::optional<SkColor> previous_profile_color)
      : primary_avatar_(std::move(primary_avatar)),
        previous_avatar_(std::move(previous_avatar)),
        current_profile_color_(
            current_profile_color.value_or(kDefaultNewProfileColor)),
        previous_profile_color_(
            previous_profile_color.value_or(kDefaultPreviousProfileColor)) {
    SetProperty(views::kElementIdentifierKey,
                kAccountSwitchingConfirmationBubbleIllustrationElementId);
    // The illustration is purely decorative.
    GetViewAccessibility().SetIsIgnored(true);
  }

  ~AccountSwitchingConfirmationIllustrationView() override = default;

  void SetPrimaryAvatar(gfx::Image avatar) {
    primary_avatar_ = std::move(avatar);
    SchedulePaint();
  }

  // views::View:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(kBubbleWidth, kNewProfileIllustrationHeight);
  }

  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    SchedulePaint();
  }

  void OnPaint(gfx::Canvas* canvas) override {
    views::View::OnPaint(canvas);
    const ui::ColorProvider* color_provider = GetColorProvider();
    if (!color_provider) {
      return;
    }

    gfx::ScopedCanvas scoped_canvas(canvas);
    canvas->Translate(
        gfx::Vector2d((width() - kNewProfileIllustrationSvgWidth) / 2, 0));
    DrawNewProfileIllustration(canvas, primary_avatar_, previous_avatar_,
                               current_profile_color_, previous_profile_color_,
                               *color_provider);
  }

 private:
  gfx::Image primary_avatar_;
  gfx::Image previous_avatar_;
  const SkColor current_profile_color_;
  const SkColor previous_profile_color_;
};

BEGIN_METADATA(AccountSwitchingConfirmationIllustrationView)
END_METADATA

class AccountSwitchingConfirmationBubbleDelegate
    : public ui::DialogModelDelegate,
      public signin::IdentityManager::Observer {
 public:
  AccountSwitchingConfirmationBubbleDelegate(
      signin::IdentityManager& identity_manager,
      AvatarToolbarButtonInterface& avatar_button,
      switches::AccountPreviewSwitchingAccountDesktopArm arm,
      CoreAccountId account_id,
      base::ScopedClosureRunner keep_visible)
      : account_id_(std::move(account_id)),
        keep_visible_(std::move(keep_visible)) {
    // Do not set `should_announce`: the anchored confirmation dialog itself
    // takes focus and is announced by screen readers on open. Passing
    // `std::nullopt` for `accessibility_label` sets the accessible name to the
    // pill text ("Account changed" or "Profile created") and preserves the
    // profile/account tooltip as the accessible description.
    clear_avatar_button_effects_ = avatar_button.SetExplicitButtonState(
        l10n_util::GetStringUTF16(GetConfirmationAvatarPillMessageId(arm)),
        /*accessibility_label=*/std::nullopt,
        base::IgnoreArgs<bool>(base::BindRepeating(
            &AccountSwitchingConfirmationBubbleDelegate::OnPillPressed,
            weak_ptr_factory_.GetWeakPtr())),
        /*should_announce=*/false);
    identity_manager_observation_.Observe(&identity_manager);
  }

  ~AccountSwitchingConfirmationBubbleDelegate() override {
    RecordOutcome(signin::AccountSwitchingConfirmationBubbleEvent::kIgnored);
    ReleaseAllState();
  }

  void SetIllustrationView(AccountSwitchingConfirmationIllustrationView* view) {
    illustration_view_tracker_.SetView(view);
  }

  void OnPillPressed() {
    RecordOutcome(
        signin::AccountSwitchingConfirmationBubbleEvent::kDismissedAvatarPill);
    CloseWidget();
  }

  void OnWidgetClosed(views::Widget::ClosedReason reason) {
    using Event = signin::AccountSwitchingConfirmationBubbleEvent;
    switch (reason) {
      case views::Widget::ClosedReason::kAcceptButtonClicked:
        RecordOutcome(Event::kAcknowledged);
        break;
      case views::Widget::ClosedReason::kCloseButtonClicked:
        RecordOutcome(Event::kDismissedCloseButton);
        break;
      case views::Widget::ClosedReason::kEscKeyPressed:
        RecordOutcome(Event::kDismissedEscapeKey);
        break;
      case views::Widget::ClosedReason::kUnspecified:
      case views::Widget::ClosedReason::kCancelButtonClicked:
      case views::Widget::ClosedReason::kLostFocus:
        RecordOutcome(Event::kIgnored);
        break;
    }
    ReleaseAllState();
  }

  void OnDialogDestroying() {
    RecordOutcome(signin::AccountSwitchingConfirmationBubbleEvent::kIgnored);
    ReleaseAllState();
  }

  base::WeakPtr<AccountSwitchingConfirmationBubbleDelegate> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  // signin::IdentityManager::Observer:
  void OnExtendedAccountInfoUpdated(const AccountInfo& info) override {
    if (info.GetAccountId() != account_id_) {
      return;
    }
    if (auto* illustration_view =
            views::AsViewClass<AccountSwitchingConfirmationIllustrationView>(
                illustration_view_tracker_.view())) {
      illustration_view->SetPrimaryAvatar(
          info.GetAvatarImage().value_or(gfx::Image()));
    }
  }

  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override {
    if (event_details.GetEventTypeFor(signin::ConsentLevel::kSignin) !=
            signin::PrimaryAccountChangeEvent::Type::kNone &&
        event_details.GetCurrentState().primary_account.account_id !=
            account_id_) {
      CloseForInvalidation();
    }
  }

  void OnRefreshTokenRemovedForAccount(
      const CoreAccountId& account_id) override {
    if (account_id == account_id_) {
      CloseForInvalidation();
    }
  }

  void OnErrorStateOfRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info,
      const GoogleServiceAuthError& error,
      signin_metrics::SourceForRefreshTokenOperation token_operation_source)
      override {
    if (error.IsPersistentError() && account_info.account_id == account_id_) {
      CloseForInvalidation();
    }
  }

  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override {
    identity_manager_observation_.Reset();
  }

 private:
  void RecordOutcome(signin::AccountSwitchingConfirmationBubbleEvent event) {
    if (outcome_recorded_) {
      return;
    }
    outcome_recorded_ = true;
    signin::RecordAccountSwitchingConfirmationBubbleEvent(event);
  }

  void CloseForInvalidation() {
    RecordOutcome(signin::AccountSwitchingConfirmationBubbleEvent::
                      kClosedAccountInvalidated);
    CloseWidget();
  }

  void ReleaseAllState() {
    identity_manager_observation_.Reset();
    clear_avatar_button_effects_.RunAndReset();
    keep_visible_.RunAndReset();
  }

  void CloseWidget() {
    identity_manager_observation_.Reset();
    clear_avatar_button_effects_.RunAndReset();
    if (!dialog_model() || !dialog_model()->host()) {
      return;
    }
    auto* host =
        static_cast<views::BubbleDialogModelHost*>(dialog_model()->host());
    if (views::Widget* widget = host->GetWidget();
        widget && !widget->IsClosed()) {
      // Close via `Widget::CloseWithReason()` rather than
      // `dialog_model()->host()->Close()` because
      // `BubbleDialogModelHost::Close()` resets `model_` synchronously while
      // `MakeCloseSynchronous` + `DeleteSoon` keeps the widget alive until the
      // next task (see crbug.com/595494246).
      widget->CloseWithReason(views::Widget::ClosedReason::kUnspecified);
    }
  }

  const CoreAccountId account_id_;
  bool outcome_recorded_ = false;
  views::ViewTracker illustration_view_tracker_;
  base::ScopedClosureRunner keep_visible_;
  base::ScopedClosureRunner clear_avatar_button_effects_;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
  base::WeakPtrFactory<AccountSwitchingConfirmationBubbleDelegate>
      weak_ptr_factory_{this};
};

// Free helper bound to `MakeCloseSynchronous` so `on_close` still runs if
// `Widget::CloseNow()` or direct native destruction destroys the delegate
// before invoking the synchronous close callback.
void OnConfirmationBubbleWidgetClosed(
    base::WeakPtr<AccountSwitchingConfirmationBubbleDelegate> delegate,
    views::Widget::ClosedCallback on_close,
    views::Widget::ClosedReason reason) {
  if (delegate) {
    delegate->OnWidgetClosed(reason);
  }
  if (on_close) {
    std::move(on_close).Run(reason);
  }
}

}  // namespace

std::unique_ptr<views::Widget> CreateAccountSwitchingConfirmationBubble(
    Profile& profile,
    signin::IdentityManager& identity_manager,
    AvatarToolbarButtonInterface& avatar_button,
    views::BubbleAnchor anchor,
    base::ScopedClosureRunner keep_visible,
    const CoreAccountInfo& account,
    const AccountInfo& previous_account,
    views::Widget::ClosedCallback on_close) {
  CHECK(!anchor.IsNull());
  CHECK(!account.IsEmpty());
  CHECK(!account.email.empty());

  const switches::AccountPreviewSwitchingAccountDesktopArm arm =
      switches::kAccountPreviewSwitchingAccountDesktopArm.Get();

  auto model_delegate =
      std::make_unique<AccountSwitchingConfirmationBubbleDelegate>(
          identity_manager, avatar_button, arm, account.account_id,
          std::move(keep_visible));
  auto* model_delegate_ptr = model_delegate.get();

  const std::u16string account_email = base::UTF8ToUTF16(account.email);

  ui::DialogModel::Builder dialog_model_builder(std::move(model_delegate));
  dialog_model_builder
      .SetInternalName("AccountSwitchingConfirmationBubbleViews")
      .OverrideShowCloseButton(true)
      .DisableCloseOnDeactivate()
      .SetDialogDestroyingCallback(base::BindOnce(
          &AccountSwitchingConfirmationBubbleDelegate::OnDialogDestroying,
          base::Unretained(model_delegate_ptr)));

  switch (arm) {
    case switches::AccountPreviewSwitchingAccountDesktopArm::kInProfileSwitch:
      dialog_model_builder
          .SetTitle(l10n_util::GetStringFUTF16(
              IDS_ACCOUNT_SWITCHING_IN_PROFILE_CONFIRMATION_BUBBLE_TITLE,
              account_email))
          .AddParagraph(
              ui::DialogModelLabel(
                  IDS_ACCOUNT_SWITCHING_IN_PROFILE_CONFIRMATION_BUBBLE_BODY)
                  .set_is_secondary(),
              /*header=*/std::u16string(),
              kAccountSwitchingConfirmationBubblePrimaryBodyElementId)
          .AddParagraph(
              ui::DialogModelLabel(
                  IDS_ACCOUNT_SWITCHING_IN_PROFILE_CONFIRMATION_BUBBLE_RELOAD_NOTICE)
                  .set_is_secondary(),
              /*header=*/std::u16string(),
              kAccountSwitchingConfirmationBubbleSecondaryBodyElementId);
      break;
    case switches::AccountPreviewSwitchingAccountDesktopArm::kNewProfile:
      dialog_model_builder
          .SetTitle(l10n_util::GetStringUTF16(
              IDS_ACCOUNT_SWITCHING_NEW_PROFILE_CONFIRMATION_BUBBLE_TITLE))
          .AddParagraph(
              ui::DialogModelLabel(
                  l10n_util::GetStringFUTF16(
                      IDS_ACCOUNT_SWITCHING_NEW_PROFILE_CONFIRMATION_BUBBLE_BODY,
                      account_email))
                  .set_is_secondary(),
              /*header=*/std::u16string(),
              kAccountSwitchingConfirmationBubblePrimaryBodyElementId);
      break;
  }

  dialog_model_builder.AddOkButton(
      base::DoNothing(),
      ui::DialogModel::Button::Params()
          .SetLabel(l10n_util::GetStringUTF16(
              IDS_ACCOUNT_SWITCHING_CONFIRMATION_BUBBLE_GOT_IT_BUTTON))
          .SetId(kAccountSwitchingConfirmationBubbleActionButtonElementId));

  auto bubble_delegate = std::make_unique<views::BubbleDialogModelHost>(
      dialog_model_builder.Build(), anchor, views::BubbleBorder::TOP_RIGHT);
  bubble_delegate->set_fixed_width(kBubbleWidth);
  views::BubbleDialogModelHost* bubble_delegate_ptr = bubble_delegate.get();
  std::unique_ptr<views::Widget> widget =
      views::BubbleDialogDelegate::CreateBubble(
          bubble_delegate.release(),
          base::BindOnce(&OnConfirmationBubbleWidgetClosed,
                         model_delegate_ptr->GetWeakPtr(),
                         std::move(on_close)));

  if (arm ==
      switches::AccountPreviewSwitchingAccountDesktopArm::kInProfileSwitch) {
    if (views::View* contents_view = bubble_delegate_ptr->GetContentsView()) {
      for (views::View* child : contents_view->children()) {
        if (child->GetProperty(views::kElementIdentifierKey) ==
            kAccountSwitchingConfirmationBubbleSecondaryBodyElementId) {
          if (const gfx::Insets* current_margins =
                  child->GetProperty(views::kMarginsKey)) {
            gfx::Insets updated_margins = *current_margins;
            updated_margins.set_top(kInProfileParagraphSpacing);
            child->SetProperty(views::kMarginsKey, updated_margins);
          }
          break;
        }
      }
    }
  }

  if (views::BubbleFrameView* frame_view =
          bubble_delegate_ptr->GetBubbleFrameView()) {
    if (auto* title_label =
            views::AsViewClass<views::Label>(frame_view->title())) {
      title_label->SetTextStyle(views::style::STYLE_HEADLINE_4);
      title_label->SetAllowCharacterBreak(true);
    }
    if (arm ==
        switches::AccountPreviewSwitchingAccountDesktopArm::kNewProfile) {
      const AccountInfo extended_account =
          identity_manager.FindExtendedAccountInfo(account);
      auto illustration_view =
          std::make_unique<AccountSwitchingConfirmationIllustrationView>(
              extended_account.GetAvatarImage().value_or(gfx::Image()),
              previous_account.GetAvatarImage().value_or(gfx::Image()),
              GetProfileHighlightColor(profile),
              GetPreviousProfileHighlightColor(profile,
                                               previous_account.GetGaiaId()));
      model_delegate_ptr->SetIllustrationView(illustration_view.get());
      bubble_delegate_ptr->SetHeaderView(std::move(illustration_view));
    }
    bubble_delegate_ptr->SizeToContents();
  }

  signin::RecordAccountSwitchingConfirmationBubbleEvent(
      signin::AccountSwitchingConfirmationBubbleEvent::kShown);
  return widget;
}
