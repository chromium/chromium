// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/passwords/manage_passwords_list_view.h"

#include <memory>
#include <utility>

#include "base/feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/passwords/ui_utils.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/ui/views/controls/rich_hover_button.h"
#include "chrome/browser/ui/views/passwords/manage_passwords_view_ids.h"
#include "chrome/grit/generated_resources.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/vector_icons/vector_icons.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/favicon_size.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/separator.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"

using password_manager::metrics_util::PasswordManagementBubbleInteractions;

ManagePasswordsListView::ManagePasswordsListView(
    base::span<std::unique_ptr<password_manager::PasswordForm> const>
        credentials,
    ui::ImageModel favicon,
    base::RepeatingCallback<void(password_manager::PasswordForm)>
        on_row_clicked_callback,
    base::RepeatingClosure on_navigate_to_settings_clicked_callback,
    bool is_account_storage_available) {
  SetOrientation(views::BoxLayout::Orientation::kVertical);

  views::View* credentials_container = this;
  if (base::FeatureList::IsEnabled(
          password_manager::features::kManagePasswordsBubbleScrollableList)) {
    // Caps the scrollable credential list height (~9.5 rows at ~40dp each) so
    // the full bubble (title, list, and "Manage passwords" footer) fits within
    // a 720dp viewport (e.g., 1080p at 150% display scaling) and cuts mid-row
    // to hint at scrollability when overlay scrollbars are hidden. Comparable
    // to other location-bar and toolbar bubbles (e.g., 400dp in
    // scroll_media_preview.cc, 420dp / 10.5 rows in page_info_main_view.cc,
    // 448dp in extensions_menu_view.cc).
    static constexpr int kMaxCredentialsListHeight = 380;
    auto* scroll_view = AddChildView(std::make_unique<views::ScrollView>());
    scroll_view->ClipHeightTo(0, kMaxCredentialsListHeight);
    scroll_view->SetHorizontalScrollBarMode(
        views::ScrollView::ScrollBarMode::kDisabled);
    scroll_view->SetDrawOverflowIndicator(false);
    auto list_container = std::make_unique<views::BoxLayoutView>();
    list_container->SetOrientation(views::BoxLayout::Orientation::kVertical);
    credentials_container = scroll_view->SetContents(std::move(list_container));
  }

  for (const std::unique_ptr<password_manager::PasswordForm>& password_form :
       credentials) {
    ui::ImageModel store_icon;
    if (is_account_storage_available && !password_form->IsUsingAccountStore()) {
      store_icon = ui::ImageModel::FromVectorIcon(
          features::IsRoundedIconsEnabled() ? vector_icons::kCloudOffIcon
                                            : vector_icons::kNotUploadedOldIcon,
          ui::kColorIcon, gfx::kFaviconSize);
    }

    std::unique_ptr<RichHoverButton> list_item =
        std::make_unique<RichHoverButton>(
            base::BindRepeating(
                [](base::RepeatingCallback<void(password_manager::PasswordForm)>
                       on_row_clicked_callback,
                   const password_manager::PasswordForm& password_form) {
                  on_row_clicked_callback.Run(password_form);
                  PasswordManagementBubbleInteractions user_interaction =
                      password_form.GetNoteWithEmptyUniqueDisplayName().empty()
                          ? PasswordManagementBubbleInteractions::
                                kCredentialRowWithoutNoteClicked
                          : PasswordManagementBubbleInteractions::
                                kCredentialRowWithNoteClicked;
                  password_manager::metrics_util::
                      LogUserInteractionsInPasswordManagementBubble(
                          user_interaction);
                },
                on_row_clicked_callback, *password_form),
            /*main_image_icon=*/favicon,
            /*title_text=*/GetDisplayUsername(*password_form),
            /*subtitle_text=*/std::u16string(),
            /*action_image_icon=*/
            ui::ImageModel::FromVectorIcon(
                features::IsRoundedIconsEnabled()
                    ? vector_icons::kArrowRightFlippableIcon
                    : vector_icons::kSubmenuArrowOldIcon,
                ui::kColorIcon),
            /*state_icon=*/store_icon);

    if (is_account_storage_available && !password_form->IsUsingAccountStore()) {
      list_item->GetViewAccessibility().SetName(l10n_util::GetStringFUTF16(
          IDS_PASSWORD_MANAGER_MANAGEMENT_BUBBLE_LIST_ITEM_DEVICE_ONLY_ACCESSIBLE_TEXT,
          GetDisplayUsername(*password_form)));
    }

    credentials_container->AddChildView(std::move(list_item));
  }

  AddChildView(std::make_unique<views::Separator>())
      ->SetBorder(views::CreateEmptyBorder(
          gfx::Insets::VH(ChromeLayoutProvider::Get()->GetDistanceMetric(
                              DISTANCE_CONTENT_LIST_VERTICAL_SINGLE),
                          0)));

  auto* manage_passwords_button =
      AddChildView(std::make_unique<RichHoverButton>(
          std::move(on_navigate_to_settings_clicked_callback),
          /*main_image_icon=*/
          ui::ImageModel::FromVectorIcon(features::IsRoundedIconsEnabled()
                                             ? vector_icons::kSettingsFilledIcon
                                             : vector_icons::kSettingsOldIcon,
                                         ui::kColorIcon),
          /*title_text=*/
          l10n_util::GetStringUTF16(
              IDS_PASSWORD_MANAGER_MANAGE_PASSWORDS_BUTTON),
          /*subtitle_text=*/std::u16string(),
          /*action_image_icon=*/
          ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? vector_icons::kOpenInNewFlippableIcon
                  : vector_icons::kLaunchOldIcon,
              ui::kColorIconSecondary,
              GetLayoutConstant(LayoutConstant::kPageInfoIconSize))));
  manage_passwords_button->SetID(static_cast<int>(
      password_manager::ManagePasswordsViewIDs::kManagePasswordsButton));
  manage_passwords_button->SetTooltipText(
      l10n_util::GetStringUTF16(IDS_PASSWORD_MANAGER_MANAGE_PASSWORDS_BUTTON));

  SetProperty(views::kElementIdentifierKey, kTopView);
}

ManagePasswordsListView::~ManagePasswordsListView() = default;

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(ManagePasswordsListView, kTopView);

BEGIN_METADATA(ManagePasswordsListView)
END_METADATA
