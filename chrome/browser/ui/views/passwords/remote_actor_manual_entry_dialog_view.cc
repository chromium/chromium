// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/passwords/remote_actor_manual_entry_dialog_view.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ref.h"
#include "base/types/expected.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/favicon/favicon_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/passwords/ui_utils.h"
#include "chrome/browser/ui/tabs/public/tab_dialog_manager.h"
#include "chrome/grit/generated_resources.h"
#include "components/favicon/core/favicon_service.h"
#include "components/favicon_base/favicon_types.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "components/url_formatter/elide_url.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/web_contents.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/ime/text_input_flags.h"
#include "ui/base/ime/text_input_type.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/ui_base_types.mojom.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/text_constants.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/image_button_factory.h"
#include "ui/views/controls/button/toggle_button.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/layout/delegating_layout_manager.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/layout/table_layout.h"
#include "ui/views/layout/table_layout_view.h"
#include "ui/views/style/typography.h"
#include "ui/views/vector_icons.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace {

// Layout metrics aligned with the Chrome Desktop manual credential entry spec.
constexpr int kDialogContentMargin = 20;
constexpr int kHeaderIconSize = 20;
constexpr int kHeaderTitleGap = 6;
constexpr int kHeaderRowGap = 6;
constexpr int kHeaderBottomMargin = 16;
constexpr int kSiteFaviconSize = 16;
constexpr int kSiteRowLeftInset = 2;
constexpr int kSiteRowGap = 8;
constexpr int kFormLabelToFieldGap = 24;
constexpr int kFormRowGap = 12;
constexpr int kFormBottomMargin = 8;
constexpr int kFieldMinHeight = 36;
constexpr int kPasswordEyeButtonPadding = 4;
constexpr int kPasswordEyeContainerInset = 4;
constexpr int kFooterIconSize = 20;
constexpr int kFooterVerticalMargin = 16;
constexpr int kFooterGap = 8;

// Container that overlays a visibility toggle button on the trailing edge of a
// password `views::Textfield` without exposing plaintext via a wrapper AX node.
class PasswordFieldContainer : public views::View,
                               public views::LayoutDelegate {
  METADATA_HEADER(PasswordFieldContainer, views::View)

 public:
  PasswordFieldContainer(std::unique_ptr<views::Textfield> textfield,
                         std::unique_ptr<views::ToggleImageButton> eye_button)
      : textfield_(*AddChildView(std::move(textfield))),
        eye_button_(*AddChildView(std::move(eye_button))) {
    SetLayoutManager(std::make_unique<views::DelegatingLayoutManager>(this));
    const int trailing_inset =
        std::max(eye_button_->GetPreferredSize({}).width() +
                     kPasswordEyeContainerInset - kPasswordEyeButtonPadding,
                 0);
    textfield_->SetExtraInsets(gfx::Insets::TLBR(0, 0, 0, trailing_inset));
  }

  ~PasswordFieldContainer() override = default;

  // views::LayoutDelegate:
  views::ProposedLayout CalculateProposedLayout(
      const views::SizeBounds& size_bounds) const override {
    const gfx::Size eye_size = eye_button_->GetPreferredSize({});
    gfx::Size preferred = textfield_->GetPreferredSize({});
    preferred.SetToMax(
        gfx::Size(eye_size.width() + kPasswordEyeContainerInset,
                  eye_size.height() + 2 * kPasswordEyeContainerInset));

    views::ProposedLayout layout;
    layout.host_size =
        gfx::Size(size_bounds.width().value_or(preferred.width()),
                  size_bounds.height().value_or(preferred.height()));
    layout.child_layouts.emplace_back(
        &textfield_.get(), textfield_->GetVisible(),
        gfx::Rect(0, 0, layout.host_size.width(), layout.host_size.height()));
    const int eye_x = std::max(layout.host_size.width() - eye_size.width() -
                                   kPasswordEyeContainerInset,
                               0);
    const int eye_y =
        std::max((layout.host_size.height() - eye_size.height()) / 2, 0);
    layout.child_layouts.emplace_back(
        &eye_button_.get(), eye_button_->GetVisible(),
        gfx::Rect(eye_x, eye_y, eye_size.width(), eye_size.height()));
    return layout;
  }

 private:
  const raw_ref<views::Textfield> textfield_;
  const raw_ref<views::ToggleImageButton> eye_button_;
};

BEGIN_METADATA(PasswordFieldContainer)
END_METADATA

std::u16string FormatSiteDomain(const url::Origin& target_origin) {
  return url_formatter::FormatOriginForSecurityDisplay(
      target_origin, url_formatter::SchemeDisplay::OMIT_CRYPTOGRAPHIC);
}

std::u16string BuildFooterLabelText(const std::u16string& account_email) {
  if (account_email.empty()) {
    return l10n_util::GetStringUTF16(
        IDS_REMOTE_ACTOR_MANUAL_ENTRY_DIALOG_SAVE_TO_GPM_LABEL_NO_EMAIL);
  }
  return l10n_util::GetStringFUTF16(
      IDS_REMOTE_ACTOR_MANUAL_ENTRY_DIALOG_SAVE_TO_GPM_LABEL, account_email);
}

}  // namespace

RemoteActorManualEntryDialogView::Params::Params() = default;
RemoteActorManualEntryDialogView::Params::Params(Params&&) noexcept = default;
RemoteActorManualEntryDialogView::Params&
RemoteActorManualEntryDialogView::Params::operator=(Params&&) noexcept =
    default;
RemoteActorManualEntryDialogView::Params::~Params() = default;

// static
std::unique_ptr<RemoteActorManualEntryDialogView>
RemoteActorManualEntryDialogView::Show(content::WebContents* web_contents,
                                       Params params,
                                       ResultCallback callback) {
  if (!web_contents) {
    return nullptr;
  }
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  tabs::TabDialogManager* manager =
      tab ? tabs::TabDialogManager::From(tab) : nullptr;
  if (!tab || !tab->CanShowModalUI() || !manager || !manager->GetHostWidget()) {
    return nullptr;
  }
  auto dialog = std::make_unique<RemoteActorManualEntryDialogView>(
      web_contents, std::move(params), std::move(callback));
  dialog->ShowTabScopedDialog(manager);
  return dialog->widget_ ? std::move(dialog) : nullptr;
}

RemoteActorManualEntryDialogView::RemoteActorManualEntryDialogView(
    content::WebContents* web_contents,
    Params params,
    ResultCallback callback)
    : callback_(std::move(callback)) {
  CHECK(!params.target_origin.opaque());
  CHECK_EQ(params.target_origin.scheme(), url::kHttpsScheme);

  const std::u16string site_domain = FormatSiteDomain(params.target_origin);
  SetModalType(ui::mojom::ModalType::kChild);
  SetShowCloseButton(false);
  SetShowTitle(false);
  SetAccessibleTitle(l10n_util::GetStringFUTF16(
      IDS_REMOTE_ACTOR_MANUAL_ENTRY_DIALOG_ACCESSIBLE_TITLE, site_domain));

  SetButtons(static_cast<int>(ui::mojom::DialogButton::kOk) |
             static_cast<int>(ui::mojom::DialogButton::kCancel));
  SetButtonLabel(ui::mojom::DialogButton::kOk,
                 l10n_util::GetStringUTF16(IDS_CONTINUE));
  SetButtonEnabled(ui::mojom::DialogButton::kOk, false);
  SetAcceptCallbackWithClose(base::BindRepeating(
      &RemoteActorManualEntryDialogView::CanAccept, base::Unretained(this)));

  set_fixed_width(views::LayoutProvider::Get()->GetDistanceMetric(
      views::DISTANCE_MODAL_DIALOG_PREFERRED_WIDTH));
  set_frame_margins({.contents = gfx::Insets(kDialogContentMargin),
                     .footnote = gfx::Insets::VH(kFooterVerticalMargin,
                                                 kDialogContentMargin)});

  auto contents = std::make_unique<views::BoxLayoutView>();
  contents->SetOrientation(views::BoxLayout::Orientation::kVertical);

  BuildHeader(contents.get(), site_domain);
  BuildForm(contents.get());
  SetContentsView(std::move(contents));
  if (params.default_save_to_gpm.has_value()) {
    SetFootnoteView(
        CreateFooterView(params.account_email, *params.default_save_to_gpm));
  }

  RequestSiteFavicon(web_contents, params.target_origin);
}

RemoteActorManualEntryDialogView::~RemoteActorManualEntryDialogView() {
  ResetViewPointers();
  widget_.reset();
  NotifyResult(base::unexpected(
      password_manager::RemoteActorManualEntryDialogDismissReason::kCancelled));
}

void RemoteActorManualEntryDialogView::ShowTabScopedDialog(
    tabs::TabDialogManager* manager) {
  SetOwnershipOfNewWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  AttachWidget(manager->CreateTabScopedDialog(this));
  manager->ShowDialog(widget_.get(),
                      std::make_unique<tabs::TabDialogManager::Params>());
  // Workaround for crbug.com/451071356.
  if (views::View* focused_view = GetInitiallyFocusedView()) {
    focused_view->RequestFocus();
  }
}

void RemoteActorManualEntryDialogView::AttachWidgetForTesting(
    std::unique_ptr<views::Widget> widget) {
  AttachWidget(std::move(widget));
}

void RemoteActorManualEntryDialogView::AttachWidget(
    std::unique_ptr<views::Widget> widget) {
  CHECK(widget);
  widget_ = std::move(widget);
  widget_->MakeCloseSynchronous(
      base::BindOnce(&RemoteActorManualEntryDialogView::OnWidgetClosed,
                     base::Unretained(this)));
}

void RemoteActorManualEntryDialogView::DetachController() {
  callback_.Reset();
}

views::View* RemoteActorManualEntryDialogView::GetInitiallyFocusedView() {
  return username_textfield_;
}

bool RemoteActorManualEntryDialogView::CanAccept() const {
  if (!username_textfield_ || !password_textfield_) {
    return false;
  }
  const std::u16string_view username = username_textfield_->GetText();
  const std::u16string_view password = password_textfield_->GetText();
  return !password.empty() &&
         username.size() <=
             password_manager::kMaxSaveAgentPasswordCredentialFieldLength &&
         password.size() <=
             password_manager::kMaxSaveAgentPasswordCredentialFieldLength;
}

void RemoteActorManualEntryDialogView::OnWidgetClosed(
    views::Widget::ClosedReason reason) {
  password_manager::RemoteActorManualEntryDialogController::DialogOutcome
      outcome = base::unexpected(
          password_manager::RemoteActorManualEntryDialogDismissReason::
              kCancelled);
  if (reason == views::Widget::ClosedReason::kAcceptButtonClicked &&
      CanAccept()) {
    password_manager::RemoteActorManualEntryDialogResult result;
    result.username = std::u16string(username_textfield_->GetText());
    result.password = password_manager::PasswordString(
        std::u16string(password_textfield_->GetText()));
    result.save_to_gpm = save_to_gpm_toggle_ && save_to_gpm_toggle_->GetIsOn();
    outcome = std::move(result);
  }
  ResetViewPointers();
  widget_.reset();
  // `NotifyResult()` may destroy `this` synchronously via the controller.
  NotifyResult(std::move(outcome));
}

void RemoteActorManualEntryDialogView::ResetViewPointers() {
  username_text_changed_subscription_ = {};
  password_text_changed_subscription_ = {};
  site_favicon_view_ = nullptr;
  site_domain_label_ = nullptr;
  username_textfield_ = nullptr;
  password_textfield_ = nullptr;
  reveal_password_button_ = nullptr;
  footer_label_ = nullptr;
  save_to_gpm_toggle_ = nullptr;
}

bool RemoteActorManualEntryDialogView::
    ShouldAllowKeyEventsDuringInputProtection() const {
  return false;
}

void RemoteActorManualEntryDialogView::BuildHeader(
    views::View* parent,
    const std::u16string& site_domain) {
  auto* header = parent->AddChildView(std::make_unique<views::BoxLayoutView>());
  header->SetOrientation(views::BoxLayout::Orientation::kVertical);
  header->SetBetweenChildSpacing(kHeaderRowGap);
  header->SetProperty(views::kMarginsKey,
                      gfx::Insets::TLBR(0, 0, kHeaderBottomMargin, 0));

  // Title row: shield-with-lock icon + "Enter your sign-in info".
  auto* title_row =
      header->AddChildView(std::make_unique<views::BoxLayoutView>());
  title_row->SetOrientation(views::BoxLayout::Orientation::kHorizontal);
  title_row->SetCrossAxisAlignment(
      views::BoxLayout::CrossAxisAlignment::kCenter);
  title_row->SetBetweenChildSpacing(kHeaderTitleGap);

  title_row->AddChildView(
      std::make_unique<views::ImageView>(ui::ImageModel::FromVectorIcon(
          kShieldLockedIcon, ui::kColorIcon, kHeaderIconSize)));

  auto* title_label = title_row->AddChildView(std::make_unique<views::Label>(
      l10n_util::GetStringUTF16(IDS_REMOTE_ACTOR_MANUAL_ENTRY_DIALOG_TITLE),
      views::style::CONTEXT_DIALOG_TITLE, views::style::STYLE_HEADLINE_4));
  title_label->GetViewAccessibility().SetRole(ax::mojom::Role::kHeading);
  title_label->GetViewAccessibility().SetHierarchicalLevel(1);
  title_label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  title_label->SetMultiLine(true);
  title_row->SetFlexForView(title_label, 1);

  // Site row: 16dp favicon (with globe fallback) + formatted site domain.
  auto* site_row =
      header->AddChildView(std::make_unique<views::BoxLayoutView>());
  site_row->SetOrientation(views::BoxLayout::Orientation::kHorizontal);
  site_row->SetCrossAxisAlignment(
      views::BoxLayout::CrossAxisAlignment::kCenter);
  site_row->SetBetweenChildSpacing(kSiteRowGap);
  site_row->SetBorder(
      views::CreateEmptyBorder(gfx::Insets::TLBR(0, kSiteRowLeftInset, 0, 0)));

  site_favicon_view_ = site_row->AddChildView(
      std::make_unique<views::ImageView>(ui::ImageModel::FromVectorIcon(
          features::IsRoundedIconsEnabled() ? vector_icons::kGlobeIcon
                                            : vector_icons::kGlobeOldIcon,
          ui::kColorIcon, kSiteFaviconSize)));
  site_favicon_view_->SetImageSize(
      gfx::Size(kSiteFaviconSize, kSiteFaviconSize));

  site_domain_label_ = site_row->AddChildView(std::make_unique<views::Label>(
      site_domain, views::style::CONTEXT_LABEL,
      views::style::STYLE_BODY_4_MEDIUM,
      gfx::DirectionalityMode::DIRECTIONALITY_AS_URL));
  site_domain_label_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  site_domain_label_->SetElideBehavior(gfx::ELIDE_HEAD);
  site_row->SetFlexForView(site_domain_label_, 1);
}

void RemoteActorManualEntryDialogView::BuildForm(views::View* parent) {
  auto* form = parent->AddChildView(std::make_unique<views::TableLayoutView>());
  form->SetProperty(views::kMarginsKey,
                    gfx::Insets::TLBR(0, 0, kFormBottomMargin, 0));

  form->AddColumn(views::LayoutAlignment::kStart,
                  views::LayoutAlignment::kCenter,
                  views::TableLayout::kFixedSize,
                  views::TableLayout::ColumnSize::kUsePreferred, 0, 0)
      .AddPaddingColumn(views::TableLayout::kFixedSize, kFormLabelToFieldGap)
      .AddColumn(views::LayoutAlignment::kStretch,
                 views::LayoutAlignment::kCenter, 1.0f,
                 views::TableLayout::ColumnSize::kUsePreferred, 0, 0)
      .AddRows(1, views::TableLayout::kFixedSize)
      .AddPaddingRow(views::TableLayout::kFixedSize, kFormRowGap)
      .AddRows(1, views::TableLayout::kFixedSize);

  auto* username_label = form->AddChildView(std::make_unique<views::Label>(
      l10n_util::GetStringUTF16(IDS_PASSWORD_MANAGER_USERNAME_LABEL),
      views::style::CONTEXT_LABEL, views::style::STYLE_BODY_4));
  username_label->SetHorizontalAlignment(gfx::ALIGN_LEFT);

  username_textfield_ =
      form->AddChildView(std::make_unique<views::Textfield>());
  username_textfield_->GetViewAccessibility().SetName(*username_label);
  username_text_changed_subscription_ =
      username_textfield_->AddTextChangedCallback(
          base::BindRepeating(&RemoteActorManualEntryDialogView::
                                  UpdateFieldValidationAndAcceptButton,
                              base::Unretained(this)));

  auto* password_label = form->AddChildView(std::make_unique<views::Label>(
      l10n_util::GetStringUTF16(IDS_PASSWORD_MANAGER_PASSWORD_LABEL),
      views::style::CONTEXT_LABEL, views::style::STYLE_BODY_4));
  password_label->SetHorizontalAlignment(gfx::ALIGN_LEFT);

  auto password_textfield = std::make_unique<views::Textfield>();
  password_textfield->SetTextInputType(ui::TEXT_INPUT_TYPE_PASSWORD);
  password_textfield->GetViewAccessibility().SetName(*password_label);
  password_textfield_ = password_textfield.get();
  password_text_changed_subscription_ =
      password_textfield_->AddTextChangedCallback(
          base::BindRepeating(&RemoteActorManualEntryDialogView::
                                  UpdateFieldValidationAndAcceptButton,
                              base::Unretained(this)));

  std::unique_ptr<views::ToggleImageButton> eye_button =
      CreateRevealPasswordButton();
  reveal_password_button_ = eye_button.get();

  auto* password_container =
      form->AddChildView(std::make_unique<PasswordFieldContainer>(
          std::move(password_textfield), std::move(eye_button)));

  const int field_height = std::max(
      {kFieldMinHeight, username_textfield_->GetPreferredSize().height(),
       password_container->GetPreferredSize().height()});
  username_textfield_->SetPreferredSize(gfx::Size(0, field_height));
  password_container->SetPreferredSize(gfx::Size(0, field_height));
}

std::unique_ptr<views::ToggleImageButton>
RemoteActorManualEntryDialogView::CreateRevealPasswordButton() {
  auto eye_button = views::CreateVectorToggleImageButton(base::BindRepeating(
      &RemoteActorManualEntryDialogView::TogglePasswordVisibility,
      base::Unretained(this)));
  eye_button->SetRequestFocusOnPress(true);
  eye_button->SetBorder(views::CreateEmptyBorder(kPasswordEyeButtonPadding));
  views::InstallCircleHighlightPathGenerator(eye_button.get());
  views::FocusRing::Get(eye_button.get())->SetOutsetFocusRingDisabled(false);
  views::SetImageFromVectorIconWithColor(
      eye_button.get(),
      features::IsRoundedIconsEnabled() ? views::kVisibilityFilledIcon
                                        : views::kEyeOldIcon,
      {ui::kColorIcon, ui::kColorIconDisabled});
  views::SetToggledImageFromVectorIconWithColor(
      eye_button.get(),
      features::IsRoundedIconsEnabled() ? views::kVisibilityOffFilledIcon
                                        : views::kEyeCrossedOldIcon,
      {ui::kColorIcon, ui::kColorIconDisabled});
  const std::u16string show_password_tooltip =
      l10n_util::GetStringUTF16(IDS_MANAGE_PASSWORDS_SHOW_PASSWORD);
  eye_button->SetTooltipText(show_password_tooltip);
  eye_button->SetToggledTooltipText(
      l10n_util::GetStringUTF16(IDS_MANAGE_PASSWORDS_HIDE_PASSWORD));
  // Keep the accessible name constant across toggled states because screen
  // readers already announce whether a `ToggleImageButton` is pressed.
  eye_button->SetToggledAccessibleName(show_password_tooltip);
  // Keep the visibility toggle above the textfield hover layer.
  eye_button->SetPaintToLayer();
  eye_button->layer()->SetFillsBoundsOpaquely(false);
  return eye_button;
}

std::unique_ptr<views::View> RemoteActorManualEntryDialogView::CreateFooterView(
    const std::u16string& account_email,
    bool default_save_to_gpm) {
  auto footer = std::make_unique<views::BoxLayoutView>();
  footer->SetOrientation(views::BoxLayout::Orientation::kHorizontal);
  footer->SetCrossAxisAlignment(views::BoxLayout::CrossAxisAlignment::kCenter);
  footer->SetBetweenChildSpacing(kFooterGap);

  footer->AddChildView(
      std::make_unique<views::ImageView>(ui::ImageModel::FromVectorIcon(
          GooglePasswordManagerVectorIcon(), ui::kColorIcon, kFooterIconSize)));

  footer_label_ = footer->AddChildView(std::make_unique<views::Label>(
      BuildFooterLabelText(account_email),
      views::style::CONTEXT_DIALOG_BODY_TEXT, views::style::STYLE_BODY_4));
  footer_label_->SetEnabledColor(ui::kColorLabelForegroundSecondary);
  footer_label_->SetMultiLine(true);
  footer_label_->SetAllowCharacterBreak(true);
  footer_label_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  footer->SetFlexForView(footer_label_, 1);

  save_to_gpm_toggle_ =
      footer->AddChildView(std::make_unique<views::ToggleButton>());
  save_to_gpm_toggle_->SetIsOn(default_save_to_gpm);
  save_to_gpm_toggle_->GetViewAccessibility().SetName(*footer_label_);

  return footer;
}

void RemoteActorManualEntryDialogView::RequestSiteFavicon(
    content::WebContents* web_contents,
    const url::Origin& target_origin) {
  if (!web_contents) {
    return;
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  if (!profile) {
    return;
  }
  favicon::FaviconService* favicon_service =
      FaviconServiceFactory::GetForProfile(profile,
                                           ServiceAccessType::EXPLICIT_ACCESS);
  if (!favicon_service) {
    return;
  }
  favicon_service->GetRawFaviconForPageURL(
      target_origin.GetURL(),
      {favicon_base::IconType::kFavicon, favicon_base::IconType::kTouchIcon,
       favicon_base::IconType::kTouchPrecomposedIcon,
       favicon_base::IconType::kWebManifestIcon},
      /*desired_size_in_pixel=*/kSiteFaviconSize,
      /*fallback_to_host=*/true,
      base::BindOnce(&RemoteActorManualEntryDialogView::OnFaviconReady,
                     weak_ptr_factory_.GetWeakPtr()),
      &favicon_tracker_);
}

void RemoteActorManualEntryDialogView::OnFaviconReady(
    const favicon_base::FaviconRawBitmapResult& result) {
  if (!site_favicon_view_ || !result.is_valid()) {
    return;
  }
  gfx::Image image = gfx::Image::CreateFrom1xPNGBytes(result.bitmap_data);
  if (image.IsEmpty()) {
    return;
  }
  site_favicon_view_->SetImage(ui::ImageModel::FromImage(image));
}

void RemoteActorManualEntryDialogView::UpdateFieldValidationAndAcceptButton() {
  if (!username_textfield_ || !password_textfield_) {
    SetButtonEnabled(ui::mojom::DialogButton::kOk, false);
    return;
  }
  const std::u16string_view username = username_textfield_->GetText();
  const std::u16string_view password = password_textfield_->GetText();
  const bool username_too_long =
      username.size() >
      password_manager::kMaxSaveAgentPasswordCredentialFieldLength;
  const bool password_too_long =
      password.size() >
      password_manager::kMaxSaveAgentPasswordCredentialFieldLength;
  username_textfield_->SetInvalid(username_too_long);
  password_textfield_->SetInvalid(password_too_long);
  SetButtonEnabled(ui::mojom::DialogButton::kOk, !password.empty() &&
                                                     !username_too_long &&
                                                     !password_too_long);
}

void RemoteActorManualEntryDialogView::TogglePasswordVisibility() {
  if (!password_textfield_) {
    return;
  }
  are_passwords_revealed_ = !are_passwords_revealed_;
  password_textfield_->SetTextInputFlags(
      password_textfield_->GetTextInputFlags() |
      ui::TEXT_INPUT_FLAG_HAS_BEEN_PASSWORD);
  password_textfield_->SetTextInputType(are_passwords_revealed_
                                            ? ui::TEXT_INPUT_TYPE_TEXT
                                            : ui::TEXT_INPUT_TYPE_PASSWORD);
  if (reveal_password_button_) {
    reveal_password_button_->SetToggled(are_passwords_revealed_);
  }
}

void RemoteActorManualEntryDialogView::NotifyResult(
    password_manager::RemoteActorManualEntryDialogController::DialogOutcome
        result) {
  if (callback_) {
    std::move(callback_).Run(std::move(result));
  }
}
