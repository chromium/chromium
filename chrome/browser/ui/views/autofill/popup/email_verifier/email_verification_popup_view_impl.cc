// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/autofill/popup/email_verifier/email_verification_popup_view_impl.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/ui/autofill/email_verifier/email_verification_popup_controller.h"
#include "chrome/browser/ui/autofill/email_verifier/email_verification_prompt_utils.h"
#include "chrome/browser/ui/views/autofill/popup/popup_view_utils.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/grit/generated_resources.h"
#include "components/autofill/core/browser/suggestions/suggestion_hiding_reason.h"
#include "components/strings/grit/components_strings.h"
#include "components/url_formatter/elide_url.h"
#include "components/vector_icons/vector_icons.h"
#include "net/base/schemeful_site.h"
#include "skia/ext/image_operations.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/ui_base_types.h"
#include "ui/color/color_id.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/gfx/text_constants.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_host.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/button/md_text_button_with_spinner.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/controls/throbber.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/style/typography.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

namespace autofill {

namespace {
constexpr int kDesiredIconSize = 20;
constexpr int kEmailVerificationMaxWidth = 400;

// The largest issuer logo, in pixels, that the header shows. A logo is resized
// on the UI thread when the icon is first painted, and its bitmap is kept alive
// while the popup is open, so an unreasonably large one is not used.
constexpr int kMaxIssuerLogoSize = 1024;

// Returns the header icon: the issuer's logo if it provides a usable one, and a
// generic email icon otherwise.
ui::ImageModel CreateHeaderIcon(const gfx::Image& issuer_logo) {
  // A logo is used only if it is square, so that it is not distorted, covers
  // the icon at 1x, and does not exceed the size limit.
  if (issuer_logo.IsEmpty() || issuer_logo.Width() != issuer_logo.Height() ||
      issuer_logo.Width() < kDesiredIconSize ||
      issuer_logo.Width() > kMaxIssuerLogoSize) {
    return ui::ImageModel::FromVectorIcon(vector_icons::kMarkEmailReadIcon,
                                          ui::kColorIcon, kDesiredIconSize);
  }
  // The decoded logo is an unscaled bitmap, which `views::ImageView` paints as
  // is. Tag it as 1x so that a HiDPI display resamples it, and resize lazily
  // per display scale so that a 2x display samples the full-resolution bitmap.
  return ui::ImageModel::FromImageSkia(
      gfx::ImageSkiaOperations::CreateResizedImage(
          gfx::ImageSkia::CreateFromBitmap(issuer_logo.AsBitmap(), 1.0f),
          skia::ImageOperations::RESIZE_BEST,
          gfx::Size(kDesiredIconSize, kDesiredIconSize)));
}
}  // namespace

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(EmailVerificationPopupViewImpl,
                                      kElementId);

EmailVerificationPopupViewImpl::EmailVerificationPopupViewImpl(
    base::WeakPtr<EmailVerificationPopupController> controller,
    views::Widget* parent_widget,
    const url::Origin& issuer_origin,
    const gfx::Image& issuer_logo,
    const std::u16string& email,
    base::OnceCallback<void(bool)> callback,
    base::RepeatingClosure on_settings_link_clicked)
    : PopupBaseView(controller,
                    parent_widget,
                    views::Widget::InitParams::Activatable::kYes),
      callback_(std::move(callback)),
      on_settings_link_clicked_(std::move(on_settings_link_clicked)) {
  CHECK(on_settings_link_clicked_);
  SetProperty(views::kElementIdentifierKey, kElementId);
  // Match `LocationBarBubbleDelegateView` for bubbles shown automatically
  // without stealing focus so assistive technologies announce the prompt.
  if constexpr (BUILDFLAG(IS_WIN)) {
    SetAccessibleWindowRole(ax::mojom::Role::kAlert);
  } else {
    SetAccessibleWindowRole(ax::mojom::Role::kAlertDialog);
  }
  SetAccessibleTitle(
      l10n_util::GetStringUTF16(IDS_AUTOFILL_EMAIL_VERIFIER_PROMPT_TITLE));
  SetBackground(views::CreateSolidBackground(ui::kColorDropdownBackground));
  // Once the popup is activated (e.g., via click or keyboard focus shortcut),
  // key presses go to its widget rather than to the page. Handle Esc here so
  // that it dismisses the popup on every platform.
  AddAccelerator(ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));

  views::BoxLayout* box_layout =
      SetLayoutManager(std::make_unique<views::BoxLayout>(
          views::BoxLayout::Orientation::kVertical));
  box_layout->set_cross_axis_alignment(
      views::BoxLayout::CrossAxisAlignment::kStretch);

  const ChromeLayoutProvider* provider = ChromeLayoutProvider::Get();
  const int kVerticalPadding = provider->GetDistanceMetric(
      views::DISTANCE_DIALOG_CONTENT_MARGIN_BOTTOM_TEXT);
  const int kHorizontalMargin =
      provider->GetDistanceMetric(views::DISTANCE_UNRELATED_CONTROL_HORIZONTAL);

  std::u16string issuer_site_string =
      url_formatter::FormatUrlForSecurityDisplay(
          net::SchemefulSite(issuer_origin).GetURL(),
          url_formatter::SchemeDisplay::OMIT_HTTP_AND_HTTPS);

  // Headline: Issuer Logo + Title (horizontal)
  auto* headline = AddChildView(
      views::Builder<views::BoxLayoutView>()
          .SetOrientation(views::BoxLayout::Orientation::kHorizontal)
          .SetCrossAxisAlignment(views::BoxLayout::CrossAxisAlignment::kCenter)
          .SetBetweenChildSpacing(provider->GetDistanceMetric(
              views::DISTANCE_RELATED_LABEL_HORIZONTAL))
          .SetBorder(views::CreateEmptyBorder(gfx::Insets::TLBR(
              kVerticalPadding, kHorizontalMargin, 0, kHorizontalMargin)))
          .Build());

  icon_view_ = headline->AddChildView(
      std::make_unique<views::ImageView>(CreateHeaderIcon(issuer_logo)));
  icon_view_->SetImageSize(gfx::Size(kDesiredIconSize, kDesiredIconSize));

  headline->AddChildView(
      views::Builder<views::Label>()
          .SetText(l10n_util::GetStringUTF16(
              IDS_AUTOFILL_EMAIL_VERIFIER_PROMPT_TITLE))
          .SetTextStyle(views::style::TextStyle::STYLE_BODY_3_MEDIUM)
          .SetAccessibleRole(ax::mojom::Role::kHeading)
          .Build());

  // Body (explanatory text with link to settings)
  auto* body = AddChildView(
      views::Builder<views::BoxLayoutView>()
          .SetOrientation(views::BoxLayout::Orientation::kVertical)
          .SetCrossAxisAlignment(views::BoxLayout::CrossAxisAlignment::kStretch)
          .SetBorder(views::CreateEmptyBorder(gfx::Insets::TLBR(
              kVerticalPadding / 2, kHorizontalMargin, 0, kHorizontalMargin)))
          .Build());

  const EmailVerificationPromptBody prompt_body =
      FormatEmailVerificationPromptBody(issuer_site_string, email);

  views::StyledLabel::RangeStyleInfo link_style =
      views::StyledLabel::RangeStyleInfo::CreateForLink(base::BindRepeating(
          &EmailVerificationPopupViewImpl::OnSettingsLinkClicked,
          base::Unretained(this)));
  link_style.text_style = views::style::STYLE_LINK_4;

  description_label_ = body->AddChildView(
      views::Builder<views::StyledLabel>()
          .SetText(prompt_body.text)
          .SetDefaultTextStyle(views::style::TextStyle::STYLE_BODY_4)
          .SetDefaultEnabledColorId(ui::kColorLabelForegroundSecondary)
          .SetHorizontalAlignment(gfx::HorizontalAlignment::ALIGN_LEFT)
          .AddStyleRange(prompt_body.link_range, link_style)
          .Build());
  // Ignore the `StyledLabel` container itself so that its child `Label`s and
  // `LinkFragment` are exposed directly under the popup, letting screen readers
  // announce the link text rather than the full paragraph when focusing the
  // link.
  description_label_->GetViewAccessibility().SetIsIgnored(true);

  // Controls (buttons row)
  auto* controls = AddChildView(
      views::Builder<views::BoxLayoutView>()
          .SetOrientation(views::BoxLayout::Orientation::kHorizontal)
          .SetMainAxisAlignment(views::BoxLayout::MainAxisAlignment::kEnd)
          .SetBetweenChildSpacing(provider->GetDistanceMetric(
              views::DISTANCE_RELATED_BUTTON_HORIZONTAL))
          .SetBorder(views::CreateEmptyBorder(
              gfx::Insets::TLBR(kVerticalPadding, kHorizontalMargin,
                                kVerticalPadding, kHorizontalMargin)))
          .Build());

  cancel_button_ = controls->AddChildView(
      views::Builder<views::MdTextButton>()
          .SetText(l10n_util::GetStringUTF16(
              IDS_AUTOFILL_EMAIL_VERIFIER_PROMPT_NOT_NOW))
          .SetStyle(ui::ButtonStyle::kTonal)
          .SetCallback(
              base::BindRepeating(&EmailVerificationPopupViewImpl::OnCancel,
                                  base::Unretained(this)))
          .SetID(static_cast<int>(PopupViewId::kCancelButton))
          .Build());

  confirm_button_ = controls->AddChildView(
      views::Builder<views::MdTextButtonWithSpinner>()
          .SetText(l10n_util::GetStringUTF16(
              IDS_AUTOFILL_EMAIL_VERIFIER_PROMPT_VERIFY))
          .SetStyle(ui::ButtonStyle::kProminent)
          .SetCallback(
              base::BindRepeating(&EmailVerificationPopupViewImpl::OnConfirm,
                                  base::Unretained(this)))
          .SetID(static_cast<int>(PopupViewId::kConfirmButton))
          .Build());
}

EmailVerificationPopupViewImpl::~EmailVerificationPopupViewImpl() = default;

void EmailVerificationPopupViewImpl::ShowLoadingState() {
  if (confirm_button_) {
    // Per UX, the button keeps its prominent color while loading instead of
    // greying out, so it is not disabled via SetEnabled(), which would also
    // grey out the spinner. Instead, make it inert: ignore mouse events (no
    // hover/press ink drop), take it out of the focus order, and expose it as
    // disabled to assistive technologies.
    confirm_button_->SetCanProcessEventsWithinSubtree(false);
    confirm_button_->SetFocusBehavior(views::View::FocusBehavior::NEVER);
    views::InkDrop::Get(confirm_button_)
        ->SetMode(views::InkDropHost::InkDropMode::OFF);
    confirm_button_->SetState(views::Button::STATE_NORMAL);
    confirm_button_->GetViewAccessibility().SetIsEnabled(false);

    // Pin the button to its current size before hiding the label; otherwise it
    // would shrink to fit just the spinner.
    confirm_button_->SetPreferredSize(confirm_button_->GetPreferredSize());
    const std::u16string label(confirm_button_->GetText());
    confirm_button_->SetText(std::u16string());
    // SetText() also sets the accessible name, so restore it afterwards to keep
    // the button's name as "Verify" rather than empty.
    confirm_button_->GetViewAccessibility().SetName(label);
    confirm_button_->SetSpinnerVisible(true);
    confirm_button_->GetViewAccessibility().AnnounceText(
        l10n_util::GetStringUTF16(IDS_EMAIL_VERIFICATION_LOADING));
  }
  if (cancel_button_) {
    cancel_button_->SetEnabled(false);
  }
}

views::Throbber* EmailVerificationPopupViewImpl::throbber_for_testing() {
  return confirm_button_ && confirm_button_->GetSpinnerVisible()
             ? confirm_button_->GetSpinnerForTesting()  // IN-TEST
             : nullptr;
}

void EmailVerificationPopupViewImpl::Hide() {
  weak_ptr_factory_.InvalidateWeakPtrs();
  DoHide();
}

bool EmailVerificationPopupViewImpl::Show() {
  if (!DoShow(/*show_inactive=*/true)) {
    return false;
  }
  input_protector_.VisibilityChanged(true);
  if (views::Widget* widget = GetWidget()) {
    views::View* root_view = widget->GetRootView();
    root_view->GetViewAccessibility().SetDescription(
        l10n_util::GetStringUTF16(IDS_SHOW_BUBBLE_INACTIVE_DESCRIPTION));
    // On Windows, a native accessibility event can synchronously re-enter the
    // UI thread and destroy `this`. Do not access members after this call.
    root_view->GetViewAccessibility().NotifyEvent(ax::mojom::Event::kAlert,
                                                  /*send_native_event=*/true);
  }
  return true;
}

bool EmailVerificationPopupViewImpl::OverlapsWithPictureInPictureWindow()
    const {
  return BoundsOverlapWithPictureInPictureWindow(GetBoundsInScreen());
}

bool EmailVerificationPopupViewImpl::IsActive() const {
  const views::Widget* widget = GetWidget();
  return widget && widget->IsActive();
}

gfx::Size EmailVerificationPopupViewImpl::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  int width =
      std::min(views::View::CalculatePreferredSize(available_size).width(),
               kEmailVerificationMaxWidth);
  return gfx::Size(width,
                   GetLayoutManager()->GetPreferredHeightForWidth(this, width));
}

bool EmailVerificationPopupViewImpl::AcceleratorPressed(
    const ui::Accelerator& accelerator) {
  if (accelerator.key_code() == ui::VKEY_ESCAPE) {
    // Esc dismisses the popup without declining. The controller ignores this
    // while the popup is loading, like other dismissals.
    HideController(SuggestionHidingReason::kUserAborted);
    return true;
  }
  return PopupBaseView::AcceleratorPressed(accelerator);
}

views::View* EmailVerificationPopupViewImpl::GetInitiallyFocusedView() {
  // Default keyboard focus (e.g., via Alt+Shift+A / F6) to the safe "Not now"
  // button rather than a body link or "Verify". Return nullptr while loading so
  // focus shortcuts skip the non-actionable spinner state.
  return cancel_button_ && cancel_button_->GetEnabled() ? cancel_button_.get()
                                                        : nullptr;
}

void EmailVerificationPopupViewImpl::OnConfirm(const ui::Event& event) {
  if (input_protector_.IsPossiblyUnintendedInteraction(
          event, /*allow_key_events=*/false)) {
    return;
  }
  if (callback_) {
    std::move(callback_).Run(true);
  }
}

void EmailVerificationPopupViewImpl::OnCancel(const ui::Event& event) {
  if (callback_) {
    std::move(callback_).Run(false);
  }
}

void EmailVerificationPopupViewImpl::OnSettingsLinkClicked(
    const ui::Event& event) {
  if (input_protector_.IsPossiblyUnintendedInteraction(
          event, /*allow_key_events=*/false)) {
    return;
  }
  on_settings_link_clicked_.Run();
}

BEGIN_METADATA(EmailVerificationPopupViewImpl)
END_METADATA

// static
base::WeakPtr<EmailVerificationPopupView> EmailVerificationPopupView::Show(
    base::WeakPtr<EmailVerificationPopupController> controller,
    views::Widget* parent_widget,
    const url::Origin& issuer_origin,
    const gfx::Image& issuer_logo,
    const std::u16string& email,
    base::OnceCallback<void(bool)> callback,
    base::RepeatingClosure on_settings_link_clicked) {
  return EmailVerificationPopupViewImpl::Show(
      controller, parent_widget, issuer_origin, issuer_logo, email,
      std::move(callback), std::move(on_settings_link_clicked));
}

// static
base::WeakPtr<EmailVerificationPopupViewImpl>
EmailVerificationPopupViewImpl::Show(
    base::WeakPtr<EmailVerificationPopupController> controller,
    views::Widget* parent_widget,
    const url::Origin& issuer_origin,
    const gfx::Image& issuer_logo,
    const std::u16string& email,
    base::OnceCallback<void(bool)> callback,
    base::RepeatingClosure on_settings_link_clicked) {
  auto* view = new EmailVerificationPopupViewImpl(
      controller, parent_widget, issuer_origin, issuer_logo, email,
      std::move(callback), std::move(on_settings_link_clicked));
  base::WeakPtr<EmailVerificationPopupViewImpl> weak_ptr =
      view->weak_ptr_factory_.GetWeakPtr();
  if (!view->Show() && weak_ptr) {
    weak_ptr->Hide();
  }
  return weak_ptr;
}

}  // namespace autofill
