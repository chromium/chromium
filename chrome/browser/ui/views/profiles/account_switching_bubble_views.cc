// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/number_formatting.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "cc/paint/paint_flags.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/signin/account_switching_manager.h"
#include "chrome/browser/ui/signin/account_preview_utils.h"
#include "chrome/browser/ui/signin/account_switching_bubble.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_change_event.h"
#include "components/sync/protocol/sync_enums.pb.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "third_party/skia/include/core/SkPath.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/models/image_model.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/ui_base_types.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_key.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/range/range.h"
#include "ui/gfx/text_constants.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/border.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/bubble/tooltip_icon.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/layout/flex_layout_types.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/layout/table_layout.h"
#include "ui/views/style/typography.h"
#include "ui/views/style/typography_provider.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleIntroDescriptionElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(kAccountSwitchingBubbleArmDescriptionElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(kAccountSwitchingBubblePrimaryHeaderElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(kAccountSwitchingBubbleTargetHeaderElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleRecommendedTooltipElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubblePrimaryAccountNameElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleTargetAccountNameElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubblePrimaryAccountEmailElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleTargetAccountEmailElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubblePrimaryDeviceLabelElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleTargetDeviceLabelElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubblePrimaryPasswordsCountElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubblePrimaryBookmarksCountElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubblePrimaryAutofillCountElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleTargetPasswordsCountElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleTargetBookmarksCountElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleTargetAutofillCountElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(kAccountSwitchingBubbleAcceptButtonElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(kAccountSwitchingBubbleDeclineButtonElementId);

namespace {

constexpr int kDescriptionParagraphSpacing = 8;
constexpr int kCardGap = 12;
constexpr int kDefaultCardWidth = 180;
constexpr int kCardCornerRadius = 12;
constexpr int kCardBorderThickness = 2;
constexpr int kCardHorizontalPadding = 16;
constexpr int kCardHeaderTopPadding = 12;
constexpr int kCardHeaderBottomPadding = 18;
constexpr int kCardHeaderRowMinHeight = 24;
constexpr int kHeaderToAvatarSpacing = 10;
constexpr int kAvatarSize = 56;
constexpr int kAvatarToNameSpacing = 8;
constexpr int kNameToEmailSpacing = 2;
constexpr int kStatsSectionTopPadding = 10;
constexpr int kStatsSectionBottomPadding = 12;
constexpr int kStatsRowSpacing = 8;
constexpr int kStatsRowLabelValueSpacing = 8;
constexpr int kDeviceIconSize = 16;
constexpr int kTooltipIconSize = 16;
constexpr int kTooltipBubbleWidth = 240;

int GetAvatarPillMessageId() {
  switch (switches::kAccountPreviewSwitchingAccountDesktopArm.Get()) {
    case switches::AccountPreviewSwitchingAccountDesktopArm::kInProfileSwitch:
      return IDS_AVATAR_BUTTON_SWITCH_ACCOUNT;
    case switches::AccountPreviewSwitchingAccountDesktopArm::kNewProfile:
      return IDS_AVATAR_BUTTON_CREATE_PROFILE;
  }
}

int GetArmDescriptionMessageId() {
  switch (switches::kAccountPreviewSwitchingAccountDesktopArm.Get()) {
    case switches::AccountPreviewSwitchingAccountDesktopArm::kInProfileSwitch:
      return IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_DESC;
    case switches::AccountPreviewSwitchingAccountDesktopArm::kNewProfile:
      return IDS_ACCOUNT_SWITCHING_NEW_PROFILE_BUBBLE_DESC;
  }
}

const gfx::VectorIcon& GetDesktopDeviceIcon() {
  return features::IsRoundedIconsEnabled() ? kComputerCustomIcon
                                           : kHardwareComputerOldIcon;
}

const gfx::VectorIcon* GetRemoteDeviceIcon(
    sync_pb::SyncEnums_DeviceFormFactor form_factor) {
  switch (form_factor) {
    case sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE:
      return &(features::IsRoundedIconsEnabled() ? kMobileIcon
                                                 : kHardwareSmartphoneOldIcon);
    case sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_TABLET:
      return &(features::IsRoundedIconsEnabled() ? kTabletFilledIcon
                                                 : kTabletOldIcon);
    case sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP:
      return &GetDesktopDeviceIcon();
    default:
      return nullptr;
  }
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

std::unique_ptr<views::View> BuildDescriptionSection(
    const AccountInfo& target_account) {
  auto container = std::make_unique<views::BoxLayoutView>();
  container->SetOrientation(views::BoxLayout::Orientation::kVertical);
  container->SetCrossAxisAlignment(
      views::BoxLayout::CrossAxisAlignment::kStretch);
  container->SetBetweenChildSpacing(kDescriptionParagraphSpacing);

  auto* intro_label = container->AddChildView(std::make_unique<views::Label>(
      l10n_util::GetStringUTF16(IDS_ACCOUNT_SWITCHING_BUBBLE_INTRO_DESC),
      views::style::CONTEXT_LABEL, views::style::STYLE_BODY_4));
  intro_label->SetEnabledColor(ui::kColorSysOnSurface);
  intro_label->SetMultiLine(true);
  intro_label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  intro_label->SetProperty(views::kElementIdentifierKey,
                           kAccountSwitchingBubbleIntroDescriptionElementId);

  const std::u16string email = base::UTF8ToUTF16(target_account.GetEmail());
  size_t email_offset = 0;
  const std::u16string arm_text = l10n_util::GetStringFUTF16(
      GetArmDescriptionMessageId(), email, &email_offset);
  auto* arm_label = container->AddChildView(std::make_unique<views::Label>(
      arm_text, views::style::CONTEXT_LABEL, views::style::STYLE_BODY_4));
  arm_label->SetEnabledColor(ui::kColorSysOnSurface);
  arm_label->SetMultiLine(true);
  arm_label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  arm_label->SetTextStyleRange(
      views::style::STYLE_BODY_4_BOLD,
      gfx::Range(email_offset, email_offset + email.size()));
  arm_label->SetProperty(views::kElementIdentifierKey,
                         kAccountSwitchingBubbleArmDescriptionElementId);

  return container;
}

std::unique_ptr<views::View> BuildStatRow(
    const std::u16string& label_text,
    std::unique_ptr<views::View> trailing_view,
    ui::ElementIdentifier label_id = ui::ElementIdentifier()) {
  auto row = std::make_unique<views::View>();
  auto* layout = row->SetLayoutManager(std::make_unique<views::FlexLayout>());
  layout->SetOrientation(views::LayoutOrientation::kHorizontal)
      .SetCrossAxisAlignment(views::LayoutAlignment::kCenter)
      .SetMinimumCrossAxisSize(kDeviceIconSize);

  auto* label = row->AddChildView(std::make_unique<views::Label>(
      label_text, views::style::CONTEXT_LABEL, views::style::STYLE_BODY_3));
  label->SetEnabledColor(ui::kColorSysOnSurface);
  label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  label->SetElideBehavior(gfx::ELIDE_TAIL);
  label->SetProperty(
      views::kFlexBehaviorKey,
      views::FlexSpecification(views::LayoutOrientation::kHorizontal,
                               views::MinimumFlexSizeRule::kScaleToZero,
                               views::MaximumFlexSizeRule::kUnbounded));
  label->SetProperty(views::kMarginsKey,
                     gfx::Insets::TLBR(0, 0, 0, kStatsRowLabelValueSpacing));
  if (label_id) {
    label->SetProperty(views::kElementIdentifierKey, label_id);
  }

  row->AddChildView(std::move(trailing_view));
  return row;
}

std::unique_ptr<views::View> BuildCountRow(int label_message_id,
                                           size_t count,
                                           ui::ElementIdentifier count_id) {
  auto count_label = std::make_unique<views::Label>(
      base::FormatNumber(base::saturated_cast<int64_t>(count)),
      views::style::CONTEXT_LABEL, views::style::STYLE_BODY_3);
  count_label->SetEnabledColor(ui::kColorSysOnSurfaceSubtle);
  count_label->SetHorizontalAlignment(gfx::ALIGN_RIGHT);
  count_label->SetProperty(views::kElementIdentifierKey, count_id);
  return BuildStatRow(l10n_util::GetStringUTF16(label_message_id),
                      std::move(count_label));
}

std::unique_ptr<views::View> BuildDeviceRow(const std::u16string& device_label,
                                            const gfx::VectorIcon& icon,
                                            ui::ElementIdentifier label_id) {
  auto icon_view =
      std::make_unique<views::ImageView>(ui::ImageModel::FromVectorIcon(
          icon, ui::kColorSysOnSurfaceSubtle, kDeviceIconSize));
  icon_view->SetImageSize(gfx::Size(kDeviceIconSize, kDeviceIconSize));
  return BuildStatRow(device_label, std::move(icon_view), label_id);
}

struct AccountCardElementIds {
  ui::ElementIdentifier header_id;
  ui::ElementIdentifier name_id;
  ui::ElementIdentifier email_id;
  ui::ElementIdentifier device_label_id;
  ui::ElementIdentifier passwords_count_id;
  ui::ElementIdentifier bookmarks_count_id;
  ui::ElementIdentifier autofill_count_id;
};

class AccountCardView : public views::BoxLayoutView {
  METADATA_HEADER(AccountCardView, views::BoxLayoutView)

 public:
  explicit AccountCardView(bool is_recommended)
      : is_recommended_(is_recommended) {
    SetOrientation(views::BoxLayout::Orientation::kVertical);
    SetCrossAxisAlignment(views::BoxLayout::CrossAxisAlignment::kStretch);
    UpdateBorder(/*forced_colors=*/false);
  }

  ~AccountCardView() override = default;

  void SetHeaderSection(views::View* header_section) {
    header_section_ = header_section;
  }

  // views::View:
  void OnThemeChanged() override {
    views::BoxLayoutView::OnThemeChanged();
    const ui::NativeTheme* native_theme = GetNativeTheme();
    const bool forced_colors =
        native_theme && native_theme->forced_colors() !=
                            ui::ColorProviderKey::ForcedColors::kNone;
    UpdateBorder(forced_colors);
  }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    views::BoxLayoutView::OnPaintBackground(canvas);
    if (!header_section_ || header_section_->bounds().IsEmpty()) {
      return;
    }
    // Paint the top tinted header up to the border centerline so the rounded
    // border drawn in `OnPaintBorder()` overlaps cleanly without an
    // anti-aliasing seam along the top corners at fractional DPI scales.
    constexpr int kHalfBorder = kCardBorderThickness / 2;
    const gfx::Rect header_rect(
        kHalfBorder, kHalfBorder, width() - kCardBorderThickness,
        header_section_->bounds().bottom() - kHalfBorder);
    const gfx::RoundedCornersF radii(
        static_cast<float>(kCardCornerRadius - kHalfBorder),
        static_cast<float>(kCardCornerRadius - kHalfBorder), 0.0f, 0.0f);
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setStyle(cc::PaintFlags::kFill_Style);
    flags.setColor(GetColorProvider()->GetColor(ui::kColorSysSurface3));
    canvas->DrawPath(
        SkPath::RRect(gfx::RoundedRectToSkRRect(header_rect, radii)), flags);
  }

 private:
  void UpdateBorder(bool forced_colors) {
    // In normal themes, the Existing card uses `kColorSysSurface3` to blend
    // seamlessly with the tinted header. In forced-colors / Windows High
    // Contrast mode, `kColorSysSurface3` matches the dialog background, so
    // fall back to `kColorSysDivider` for visibility.
    const ui::ColorId border_color =
        is_recommended_
            ? ui::kColorSysPrimary
            : (forced_colors ? ui::kColorSysDivider : ui::kColorSysSurface3);
    SetBorder(views::CreateRoundedRectBorder(kCardBorderThickness,
                                             kCardCornerRadius, border_color));
  }

  const bool is_recommended_;
  raw_ptr<views::View> header_section_ = nullptr;
};

BEGIN_METADATA(AccountCardView)
END_METADATA

std::unique_ptr<views::View> BuildAccountCard(
    const AccountSwitchingBubbleData::AccountData& account_data,
    bool is_recommended,
    std::optional<std::u16string> device_label,
    const gfx::VectorIcon* device_icon,
    const AccountCardElementIds& element_ids) {
  const AccountInfo& account = account_data.account_info;
  auto card = std::make_unique<AccountCardView>(is_recommended);

  constexpr int kInnerHorizontalPadding =
      kCardHorizontalPadding - kCardBorderThickness;
  constexpr int kInnerHeaderTopPadding =
      kCardHeaderTopPadding - kCardBorderThickness;
  constexpr int kInnerStatsBottomPadding =
      kStatsSectionBottomPadding - kCardBorderThickness;

  // Top tinted header section: label (+ tooltip on Recommended), circular
  // avatar, optional full name, and email.
  auto header_section = std::make_unique<views::BoxLayoutView>();
  header_section->SetOrientation(views::BoxLayout::Orientation::kVertical);
  header_section->SetCrossAxisAlignment(
      views::BoxLayout::CrossAxisAlignment::kStretch);
  header_section->SetBorder(views::CreateEmptyBorder(
      gfx::Insets::TLBR(kInnerHeaderTopPadding, kInnerHorizontalPadding,
                        kCardHeaderBottomPadding, kInnerHorizontalPadding)));

  auto header_row = std::make_unique<views::View>();
  auto* header_row_layout =
      header_row->SetLayoutManager(std::make_unique<views::FlexLayout>());
  header_row_layout->SetOrientation(views::LayoutOrientation::kHorizontal)
      .SetMainAxisAlignment(views::LayoutAlignment::kCenter)
      .SetCrossAxisAlignment(views::LayoutAlignment::kCenter)
      .SetMinimumCrossAxisSize(kCardHeaderRowMinHeight);

  auto* header_label = header_row->AddChildView(std::make_unique<views::Label>(
      l10n_util::GetStringUTF16(
          is_recommended
              ? IDS_ACCOUNT_SWITCHING_BUBBLE_RECOMMENDED_ACCOUNT_HEADER
              : IDS_ACCOUNT_SWITCHING_BUBBLE_EXISTING_ACCOUNT_HEADER),
      views::style::CONTEXT_LABEL, views::style::STYLE_BODY_5_BOLD));
  header_label->SetEnabledColor(is_recommended ? ui::kColorSysPrimary
                                               : ui::kColorSysOnSurface);
  header_label->SetBackgroundColor(ui::kColorSysSurface3);
  header_label->SetElideBehavior(gfx::ELIDE_TAIL);
  header_label->SetProperty(
      views::kFlexBehaviorKey,
      views::FlexSpecification(views::LayoutOrientation::kHorizontal,
                               views::MinimumFlexSizeRule::kScaleToZero,
                               views::MaximumFlexSizeRule::kPreferred));
  header_label->SetProperty(views::kElementIdentifierKey,
                            element_ids.header_id);

  card->GetViewAccessibility().SetRole(ax::mojom::Role::kGroup);
  card->GetViewAccessibility().SetName(*header_label);

  if (is_recommended) {
    auto* tooltip_icon =
        header_row->AddChildView(std::make_unique<views::TooltipIcon>(
            l10n_util::GetStringFUTF16(
                IDS_ACCOUNT_SWITCHING_BUBBLE_RECOMMENDED_TOOLTIP,
                base::UTF8ToUTF16(account.GetEmail())),
            kTooltipIconSize));
    tooltip_icon->SetBubbleWidth(kTooltipBubbleWidth);
    tooltip_icon->SetProperty(
        views::kElementIdentifierKey,
        kAccountSwitchingBubbleRecommendedTooltipElementId);
  }
  header_section->AddChildView(std::move(header_row));

  auto* avatar_view = header_section->AddChildView(
      std::make_unique<views::ImageView>(GetAccountAvatarImageModel(account)));
  avatar_view->SetImageSize(gfx::Size(kAvatarSize, kAvatarSize));
  avatar_view->SetHorizontalAlignment(views::ImageView::Alignment::kCenter);
  avatar_view->SetProperty(views::kMarginsKey,
                           gfx::Insets::TLBR(kHeaderToAvatarSpacing, 0, 0, 0));

  const std::optional<std::string_view> full_name = account.GetFullName();
  const bool has_full_name = full_name.has_value() && !full_name->empty();
  if (has_full_name) {
    auto* name_label =
        header_section->AddChildView(std::make_unique<views::Label>(
            base::UTF8ToUTF16(*full_name), views::style::CONTEXT_LABEL,
            views::style::STYLE_BODY_3_MEDIUM));
    name_label->SetEnabledColor(ui::kColorSysOnSurface);
    name_label->SetBackgroundColor(ui::kColorSysSurface3);
    name_label->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    name_label->SetElideBehavior(gfx::ELIDE_TAIL);
    name_label->SetProperty(views::kMarginsKey,
                            gfx::Insets::TLBR(kAvatarToNameSpacing, 0, 0, 0));
    name_label->SetProperty(views::kElementIdentifierKey, element_ids.name_id);
  }

  auto* email_label =
      header_section->AddChildView(std::make_unique<views::Label>(
          base::UTF8ToUTF16(account.GetEmail()), views::style::CONTEXT_LABEL,
          views::style::STYLE_CAPTION));
  email_label->SetEnabledColor(ui::kColorSysOnSurfaceSubtle);
  email_label->SetBackgroundColor(ui::kColorSysSurface3);
  email_label->SetHorizontalAlignment(gfx::ALIGN_CENTER);
  email_label->SetElideBehavior(gfx::ELIDE_EMAIL);
  email_label->SetProperty(
      views::kMarginsKey,
      gfx::Insets::TLBR(
          has_full_name ? kNameToEmailSpacing : kAvatarToNameSpacing, 0, 0, 0));
  email_label->SetProperty(views::kElementIdentifierKey, element_ids.email_id);

  // Flex the header section so both cards align their tinted header dividers
  // even when one account omits a full name.
  auto* header_section_ptr = card->AddChildView(std::move(header_section));
  card->SetHeaderSection(header_section_ptr);
  card->SetFlexForView(header_section_ptr, 1);

  // Bottom stats section: device row (or matching spacer) plus Passwords,
  // Bookmarks, and Autofill form data counts.
  auto stats_section = std::make_unique<views::BoxLayoutView>();
  stats_section->SetOrientation(views::BoxLayout::Orientation::kVertical);
  stats_section->SetCrossAxisAlignment(
      views::BoxLayout::CrossAxisAlignment::kStretch);
  stats_section->SetBetweenChildSpacing(kStatsRowSpacing);
  stats_section->SetBorder(views::CreateEmptyBorder(
      gfx::Insets::TLBR(kStatsSectionTopPadding, kInnerHorizontalPadding,
                        kInnerStatsBottomPadding, kInnerHorizontalPadding)));

  if (device_label.has_value() && device_icon) {
    stats_section->AddChildView(BuildDeviceRow(*device_label, *device_icon,
                                               element_ids.device_label_id));
  } else {
    // Reserve the device row's height so the tinted header divider and all
    // three count rows stay aligned across both cards when no remote device
    // form factor is available.
    const int row_height =
        std::max(kDeviceIconSize,
                 views::TypographyProvider::Get().GetLineHeight(
                     views::style::CONTEXT_LABEL, views::style::STYLE_BODY_3));
    auto spacer = std::make_unique<views::View>();
    spacer->SetPreferredSize(gfx::Size(0, row_height));
    stats_section->AddChildView(std::move(spacer));
  }
  stats_section->AddChildView(BuildCountRow(
      IDS_ACCOUNT_SWITCHING_BUBBLE_PASSWORDS_LABEL,
      account_data.passwords_count, element_ids.passwords_count_id));
  stats_section->AddChildView(BuildCountRow(
      IDS_ACCOUNT_SWITCHING_BUBBLE_BOOKMARKS_LABEL,
      account_data.bookmarks_count, element_ids.bookmarks_count_id));
  stats_section->AddChildView(BuildCountRow(
      IDS_ACCOUNT_SWITCHING_BUBBLE_AUTOFILL_LABEL, account_data.autofill_count,
      element_ids.autofill_count_id));

  card->AddChildView(std::move(stats_section));
  return card;
}

std::unique_ptr<views::View> BuildAccountComparisonCards(
    const AccountSwitchingBubbleData& bubble_data) {
  auto container = std::make_unique<views::View>();
  auto* layout =
      container->SetLayoutManager(std::make_unique<views::TableLayout>());
  layout
      ->AddColumn(views::LayoutAlignment::kStretch,
                  views::LayoutAlignment::kStretch,
                  /*horizontal_resize=*/1.0f,
                  views::TableLayout::ColumnSize::kFixed, kDefaultCardWidth,
                  /*min_width=*/0)
      .AddPaddingColumn(views::TableLayout::kFixedSize, kCardGap)
      .AddColumn(views::LayoutAlignment::kStretch,
                 views::LayoutAlignment::kStretch,
                 /*horizontal_resize=*/1.0f,
                 views::TableLayout::ColumnSize::kFixed, kDefaultCardWidth,
                 /*min_width=*/0)
      .AddRows(/*n=*/1, views::TableLayout::kFixedSize);

  const AccountCardElementIds primary_ids = {
      .header_id = kAccountSwitchingBubblePrimaryHeaderElementId,
      .name_id = kAccountSwitchingBubblePrimaryAccountNameElementId,
      .email_id = kAccountSwitchingBubblePrimaryAccountEmailElementId,
      .device_label_id = kAccountSwitchingBubblePrimaryDeviceLabelElementId,
      .passwords_count_id =
          kAccountSwitchingBubblePrimaryPasswordsCountElementId,
      .bookmarks_count_id =
          kAccountSwitchingBubblePrimaryBookmarksCountElementId,
      .autofill_count_id = kAccountSwitchingBubblePrimaryAutofillCountElementId,
  };
  container->AddChildView(BuildAccountCard(
      bubble_data.primary, /*is_recommended=*/false,
      l10n_util::GetStringUTF16(IDS_ACCOUNT_SWITCHING_BUBBLE_ON_THIS_COMPUTER),
      &GetDesktopDeviceIcon(), primary_ids));

  const AccountCardElementIds target_ids = {
      .header_id = kAccountSwitchingBubbleTargetHeaderElementId,
      .name_id = kAccountSwitchingBubbleTargetAccountNameElementId,
      .email_id = kAccountSwitchingBubbleTargetAccountEmailElementId,
      .device_label_id = kAccountSwitchingBubbleTargetDeviceLabelElementId,
      .passwords_count_id =
          kAccountSwitchingBubbleTargetPasswordsCountElementId,
      .bookmarks_count_id =
          kAccountSwitchingBubbleTargetBookmarksCountElementId,
      .autofill_count_id = kAccountSwitchingBubbleTargetAutofillCountElementId,
  };
  const std::optional<std::u16string> target_device_label =
      signin::GetAccountPreviewAccountSwitchingDeviceLabel(
          bubble_data.target_preference);
  const gfx::VectorIcon* target_device_icon = GetRemoteDeviceIcon(
      bubble_data.target_preference.other_device_info.form_factor);
  container->AddChildView(
      BuildAccountCard(bubble_data.target, /*is_recommended=*/true,
                       target_device_label, target_device_icon, target_ids));

  return container;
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
    identity_manager_observation_.Reset();
    clear_avatar_button_effects_.RunAndReset();
    if (dialog_model() && dialog_model()->host()) {
      dialog_model()->host()->Close();
      return;
    }
    NotifyResult(signin::AccountSwitchingPromoResult::kDismissed);
  }

  void OnWidgetClosed(views::Widget::ClosedCallback on_close,
                      views::Widget::ClosedReason reason) {
    identity_manager_observation_.Reset();
    clear_avatar_button_effects_.RunAndReset();
    keep_visible_.RunAndReset();
    ResultCallback callback = std::move(result_callback_);
    if (on_close) {
      std::move(on_close).Run(reason);
    }
    if (callback) {
      std::move(callback).Run(
          (dismissed_by_pill_ ||
           reason == views::Widget::ClosedReason::kCloseButtonClicked ||
           reason == views::Widget::ClosedReason::kEscKeyPressed)
              ? signin::AccountSwitchingPromoResult::kDismissed
              : signin::AccountSwitchingPromoResult::kIgnored);
    }
  }

  void OnDialogDestroying() {
    identity_manager_observation_.Reset();
    clear_avatar_button_effects_.RunAndReset();
    keep_visible_.RunAndReset();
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

  void CloseForInvalidation() {
    identity_manager_observation_.Reset();
    if (dialog_model() && dialog_model()->host()) {
      // `Close()` synchronously invokes `OnWidgetClosed()`, which clears state,
      // schedules widget destruction via `on_close`, and notifies the result
      // callback.
      dialog_model()->host()->Close();
    }
  }

  void NotifyResult(signin::AccountSwitchingPromoResult result) {
    // Stop observing and collapse the avatar pill before invoking
    // `result_callback_` so synchronous account mutations or replacement
    // bubbles triggered by accepting the switch do not re-entrantly close the
    // dialog or observe stale pill state while the button callback is still
    // executing.
    identity_manager_observation_.Reset();
    clear_avatar_button_effects_.RunAndReset();
    if (result_callback_) {
      std::move(result_callback_).Run(result);
    }
  }

  const CoreAccountId primary_account_id_;
  const CoreAccountId target_account_id_;
  bool dismissed_by_pill_ = false;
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

  const AccountInfo& primary_account = bubble_data.primary.account_info;
  const AccountInfo& target_account = bubble_data.target.account_info;
  auto model_delegate = std::make_unique<AccountSwitchingBubbleDelegate>(
      identity_manager, avatar_button, primary_account.GetAccountId(),
      target_account.GetAccountId(), std::move(keep_visible),
      std::move(result_callback));
  auto* model_delegate_ptr = model_delegate.get();

  auto dialog_model =
      ui::DialogModel::Builder(std::move(model_delegate))
          .SetInternalName("AccountSwitchingBubbleViews")
          .SetTitle(
              l10n_util::GetStringUTF16(IDS_ACCOUNT_SWITCHING_BUBBLE_TITLE))
          .OverrideShowCloseButton(true)
          .DisableCloseOnDeactivate()
          .AddCustomField(
              std::make_unique<views::BubbleDialogModelHost::CustomView>(
                  BuildDescriptionSection(target_account),
                  views::BubbleDialogModelHost::FieldType::kText))
          .AddCustomField(
              std::make_unique<views::BubbleDialogModelHost::CustomView>(
                  BuildAccountComparisonCards(bubble_data),
                  views::BubbleDialogModelHost::FieldType::kControl))
          .AddOkButton(
              base::BindOnce(&AccountSwitchingBubbleDelegate::OnAccept,
                             base::Unretained(model_delegate_ptr)),
              ui::DialogModel::Button::Params()
                  .SetLabel(l10n_util::GetStringUTF16(
                      IDS_ACCOUNT_SWITCHING_BUBBLE_ACCEPT_BUTTON_LABEL))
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
  bubble_delegate->set_fixed_width(
      views::LayoutProvider::Get()->GetDistanceMetric(
          views::DISTANCE_MODAL_DIALOG_PREFERRED_WIDTH));
  return views::BubbleDialogDelegate::CreateBubble(
      bubble_delegate.release(),
      base::BindOnce(&AccountSwitchingBubbleDelegate::OnWidgetClosed,
                     model_delegate_ptr->GetWeakPtr(), std::move(on_close)));
}
