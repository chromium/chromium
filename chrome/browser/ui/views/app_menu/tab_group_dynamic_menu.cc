// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/app_menu/tab_group_dynamic_menu.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/uuid.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/favicon/favicon_service_factory.h"
#include "chrome/browser/favicon/favicon_utils.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_utils.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/tab_group_action_context_desktop.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/tab_group_menu_utils.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_group_theme.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/app_menu/app_menu_action_item.h"
#include "chrome/browser/ui/views/bookmarks/saved_tab_groups/saved_tab_group_everything_menu.h"
#include "chrome/browser/ui/views/bookmarks/saved_tab_groups/saved_tab_group_tabs_menu_model.h"
#include "chrome/grit/generated_resources.h"
#include "components/favicon/core/favicon_service.h"
#include "components/saved_tab_groups/public/features.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/saved_tab_group_tab.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/tabs/public/tab_group.h"
#include "components/vector_icons/vector_icons.h"
#include "ui/actions/actions.h"
#include "ui/base/accelerators/menu_label_accelerator_util.h"
#include "ui/base/class_property.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/gfx/favicon_size.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/view_class_properties.h"

TabGroupDynamicMenu::TabGroupDynamicMenu(BrowserWindowInterface* bwi)
    : browser_window_interface_(bwi) {}

TabGroupDynamicMenu::~TabGroupDynamicMenu() = default;

void TabGroupDynamicMenu::BuildTabGroupsAction(
    actions::BaseAction* parent_item) {
  if (!parent_item || !browser_window_interface_) {
    return;
  }

  cancelable_task_tracker_.TryCancelAll();
  Profile* profile = browser_window_interface_->GetProfile();

  tab_groups::TabGroupSyncService* tab_group_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile);

  std::vector<base::Uuid> group_ids =
      tab_groups::TabGroupMenuUtils::GetGroupsForDisplaySortedByCreationTime(
          tab_group_service);

  favicon::FaviconService* favicon_service =
      FaviconServiceFactory::GetForProfile(profile,
                                           ServiceAccessType::EXPLICIT_ACCESS);

  if (!group_ids.empty()) {
    parent_item->AddChild(AppMenuActionItem::CreateDivider());
  }

  for (size_t i = 0; i < group_ids.size(); ++i) {
    const base::Uuid& uuid = group_ids[i];
    const std::optional<tab_groups::SavedTabGroup> group =
        tab_group_service->GetGroup(uuid);

    std::u16string group_title =
        tab_groups::TabGroupMenuUtils::GetMenuTextForGroup(
            group->title(), group->saved_tabs().size());
    ui::ImageModel group_icon = ui::ImageModel::FromVectorIcon(
        features::IsRoundedIconsEnabled() ? kCircleFilledIcon
                                          : kTabGroupOldIcon,
        GetTabGroupContextMenuColorId(group->color()), gfx::kFaviconSize);

    auto group_builder = actions::ActionItem::Builder();
    group_builder.SetText(ui::EscapeMenuLabelAmpersands(group_title))
        .SetImage(group_icon)
        .SetInvokeActionCallback(base::BindRepeating(
            &TabGroupDynamicMenu::PerformTabGroupAction, base::Unretained(this),
            tab_groups::TabGroupMenuAction::Type::OPEN_IN_BROWSER,
            browser_window_interface_));
    auto group_action = std::move(group_builder).Build();
    group_action->SetProperty(tab_groups::kSavedTabGroupGuidKey,
                              std::make_unique<base::Uuid>(uuid));
    if (i == 0) {
      group_action->SetProperty(views::kElementIdentifierKey,
                                tab_groups::STGEverythingMenu::kTabGroup);
    }

    if (group->is_shared_tab_group()) {
      group_action->SetProperty(
          AppMenuActionItem::kMinorIconKey,
          std::make_unique<ui::ImageModel>(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kGroupCustomIcon
                                                : kPeopleGroupOldIcon,
              ui::kColorMenuIcon)));
    }

    BuildTabGroupCommands(group, group_action.get(), uuid, profile);
    BuildTabGroupData(group, favicon_service, group_action.get());

    parent_item->AddChild(std::move(group_action));
  }
}

void TabGroupDynamicMenu::OnFaviconDataAvailable(
    base::WeakPtr<actions::ActionItem> action_item,
    const favicon_base::FaviconImageResult& image_result) {
  if (action_item && !image_result.image.IsEmpty()) {
    action_item->SetImage(ui::ImageModel::FromImage(image_result.image));
  }
}

void TabGroupDynamicMenu::BuildTabGroupCommands(
    std::optional<tab_groups::SavedTabGroup> group,
    actions::BaseAction* parent_item,
    const base::Uuid& uuid,
    Profile* profile) {
  const bool is_local = group->local_group_id().has_value();
  auto open_or_close_item =
      actions::ActionItem::Builder(
          base::BindRepeating(
              &TabGroupDynamicMenu::PerformTabGroupAction,
              base::Unretained(this),
              is_local ? tab_groups::TabGroupMenuAction::Type::CLOSE_GROUP
                       : tab_groups::TabGroupMenuAction::Type::OPEN_IN_BROWSER,
              browser_window_interface_))
          .SetActionId(is_local ? kActionCloseTabGroup
                                : kActionTabGroupOpenInBrowser)
          .SetText(l10n_util::GetStringUTF16(
              is_local ? IDS_TAB_GROUP_HEADER_CXMENU_CLOSE_GROUP
                       : IDS_OPEN_GROUP_IN_BROWSER_MENU))
          .SetImage(ui::ImageModel::FromVectorIcon(
              is_local ? (features::IsRoundedIconsEnabled()
                              ? kTabCloseIcon
                              : kCloseGroupRefreshOldIcon)
                       : (features::IsRoundedIconsEnabled()
                              ? kOpenInBrowserIcon
                              : kOpenInBrowserOldIcon)))
          .SetProperty(AppMenuActionItem::kDisplayTypeKey,
                       AppMenuActionItem::DisplayType::kRow)
          .SetProperty(views::kElementIdentifierKey,
                       is_local ? tab_groups::STGTabsMenuModel::kCloseGroup
                                : tab_groups::STGTabsMenuModel::kOpenGroup)
          .Build();

  open_or_close_item->SetProperty(tab_groups::kSavedTabGroupGuidKey,
                                  std::make_unique<base::Uuid>(uuid));
  parent_item->AddChild(std::move(open_or_close_item));
  std::optional<std::u16string> move_text_override =
      is_local ? std::make_optional(l10n_util::GetStringUTF16(
                     IDS_TAB_GROUP_HEADER_CXMENU_MOVE_GROUP_TO_NEW_WINDOW))
               : std::nullopt;

  bool should_enable_move = true;
  if (is_local) {
    const BrowserWindowInterface* const browser_with_local_group =
        tab_groups::SavedTabGroupUtils::GetBrowserWithTabGroupId(
            group->local_group_id().value());
    if (browser_with_local_group) {
      const TabStripModel* const tsm =
          browser_with_local_group->GetTabStripModel();
      if (tsm && tsm->group_model() &&
          tsm->group_model()->GetTabGroup(group->local_group_id().value())) {
        should_enable_move =
            tsm->count() != tsm->group_model()
                                ->GetTabGroup(group->local_group_id().value())
                                ->tab_count();
      }
    }
  }

  auto move_or_open_item =
      actions::ActionItem::Builder(
          base::BindRepeating(
              &TabGroupDynamicMenu::PerformTabGroupAction,
              base::Unretained(this),
              tab_groups::TabGroupMenuAction::Type::OPEN_OR_MOVE_TO_NEW_WINDOW,
              browser_window_interface_))
          .SetActionId(kActionTabGroupOpenInNewWindow)
          .SetText(l10n_util::GetStringUTF16(
              IDS_TAB_GROUP_HEADER_CXMENU_OPEN_GROUP_IN_NEW_WINDOW))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? kMoveGroupIcon
                  : kMoveGroupToNewWindowRefreshOldIcon))
          .SetProperty(AppMenuActionItem::kDisplayTypeKey,
                       AppMenuActionItem::DisplayType::kRow)
          .SetProperty(
              views::kElementIdentifierKey,
              tab_groups::STGTabsMenuModel::kMoveGroupToNewWindowMenuItem)
          .Build();

  move_or_open_item->SetProperty(tab_groups::kSavedTabGroupGuidKey,
                                 std::make_unique<base::Uuid>(uuid));
  if (move_text_override.has_value()) {
    move_or_open_item->SetProperty(
        AppMenuActionItem::kTextOverrideKey,
        std::make_unique<std::u16string>(move_text_override.value()));
  }

  move_or_open_item->SetEnabled(should_enable_move);
  parent_item->AddChild(std::move(move_or_open_item));

  if (base::FeatureList::IsEnabled(features::kTabGroupsFocusing)) {
    bool is_group_focused = false;
    if (is_local) {
      if (const BrowserWindowInterface* browser_with_group =
              tab_groups::SavedTabGroupUtils::GetBrowserWithTabGroupId(
                  group->local_group_id().value())) {
        is_group_focused =
            browser_with_group->GetTabStripModel()->GetFocusedGroup() ==
            group->local_group_id();
      }
    }

    auto focus_item =
        actions::ActionItem::Builder(
            base::BindRepeating(
                &TabGroupDynamicMenu::PerformTabGroupAction,
                base::Unretained(this),
                tab_groups::TabGroupMenuAction::Type::FOCUS_OR_UNFOCUS_GROUP,
                browser_window_interface_))
            .SetActionId(kActionToggleTabGroupFocus)
            .SetText(l10n_util::GetStringUTF16(
                IDS_TAB_GROUP_HEADER_CXMENU_FOCUS_GROUP))
            .SetImage(ui::ImageModel::FromVectorIcon(kFilterTiltShiftIcon))
            .SetProperty(AppMenuActionItem::kDisplayTypeKey,
                         AppMenuActionItem::DisplayType::kRow)
            .SetProperty(
                views::kElementIdentifierKey,
                tab_groups::STGTabsMenuModel::kToggleGroupFocusStateMenuItem)
            .Build();

    focus_item->SetProperty(tab_groups::kSavedTabGroupGuidKey,
                            std::make_unique<base::Uuid>(uuid));
    if (is_group_focused) {
      focus_item->SetProperty(
          AppMenuActionItem::kTextOverrideKey,
          std::make_unique<std::u16string>(l10n_util::GetStringUTF16(
              IDS_TAB_GROUP_HEADER_CXMENU_UNFOCUS_GROUP)));
    }

    parent_item->AddChild(std::move(focus_item));
  }

  if (base::FeatureList::IsEnabled(features::kTabCopyLinks)) {
    auto copy_links_item =
        actions::ActionItem::Builder(
            base::BindRepeating(
                &TabGroupDynamicMenu::PerformTabGroupAction,
                base::Unretained(this),
                tab_groups::TabGroupMenuAction::Type::COPY_LINKS,
                browser_window_interface_))
            .SetActionId(kActionTabGroupCopyLinks)
            .SetText(l10n_util::GetStringUTF16(
                IDS_TAB_GROUP_HEADER_CXMENU_COPY_LINKS))
            .SetImage(ui::ImageModel::FromVectorIcon(
                features::IsRoundedIconsEnabled()
                    ? vector_icons::kContentCopyIcon
                    : vector_icons::kContentCopyOldIcon))
            .SetProperty(AppMenuActionItem::kDisplayTypeKey,
                         AppMenuActionItem::DisplayType::kRow)
            .SetProperty(views::kElementIdentifierKey,
                         tab_groups::STGTabsMenuModel::kCopyLinksMenuItem)
            .Build();

    copy_links_item->SetProperty(tab_groups::kSavedTabGroupGuidKey,
                                 std::make_unique<base::Uuid>(uuid));
    parent_item->AddChild(std::move(copy_links_item));
  }

  bool group_pinned = group->is_pinned();
  std::optional<std::u16string> pin_text_override =
      group_pinned ? std::make_optional(l10n_util::GetStringUTF16(
                         IDS_TAB_GROUP_HEADER_CXMENU_UNPIN_GROUP))
                   : std::nullopt;
  std::optional<ui::ImageModel> pin_icon_override =
      group_pinned ? std::make_optional(ui::ImageModel::FromVectorIcon(
                         features::IsRoundedIconsEnabled() ? kKeepOffIcon
                                                           : kKeepOffOldIcon))
                   : std::nullopt;

  auto pin_item =
      actions::ActionItem::Builder(
          base::BindRepeating(
              &TabGroupDynamicMenu::PerformTabGroupAction,
              base::Unretained(this),
              tab_groups::TabGroupMenuAction::Type::PIN_OR_UNPIN_GROUP,
              browser_window_interface_))
          .SetActionId(kActionTabGroupPin)
          .SetText(
              l10n_util::GetStringUTF16(IDS_TAB_GROUP_HEADER_CXMENU_PIN_GROUP))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kKeepIcon : kKeepOldIcon))
          .SetProperty(AppMenuActionItem::kDisplayTypeKey,
                       AppMenuActionItem::DisplayType::kRow)
          .SetProperty(
              views::kElementIdentifierKey,
              tab_groups::STGTabsMenuModel::kToggleGroupPinStateMenuItem)
          .Build();

  pin_item->SetProperty(tab_groups::kSavedTabGroupGuidKey,
                        std::make_unique<base::Uuid>(uuid));
  if (pin_text_override.has_value()) {
    pin_item->SetProperty(
        AppMenuActionItem::kTextOverrideKey,
        std::make_unique<std::u16string>(pin_text_override.value()));
  }
  if (pin_icon_override.has_value()) {
    pin_item->SetProperty(
        AppMenuActionItem::kIconOverrideKey,
        std::make_unique<ui::ImageModel>(pin_icon_override.value()));
  }

  parent_item->AddChild(std::move(pin_item));

  bool is_owner =
      tab_groups::SavedTabGroupUtils::IsOwnerOfSharedTabGroup(profile, uuid);
  std::optional<std::u16string> delete_text_override =
      !is_owner ? std::make_optional(
                      l10n_util::GetStringUTF16(IDS_DATA_SHARING_LEAVE_GROUP))
                : std::nullopt;

  auto delete_or_leave_item =
      actions::ActionItem::Builder(
          base::BindRepeating(
              &TabGroupDynamicMenu::PerformTabGroupAction,
              base::Unretained(this),
              tab_groups::TabGroupMenuAction::Type::DELETE_GROUP,
              browser_window_interface_))
          .SetActionId(kActionTabGroupDelete)
          .SetText(l10n_util::GetStringUTF16(
              IDS_TAB_GROUP_HEADER_CXMENU_DELETE_GROUP))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kTabCloseIcon
                                                : kCloseGroupRefreshOldIcon))
          .SetProperty(AppMenuActionItem::kDisplayTypeKey,
                       AppMenuActionItem::DisplayType::kRow)
          .SetProperty(views::kElementIdentifierKey,
                       is_owner
                           ? tab_groups::STGTabsMenuModel::kDeleteGroupMenuItem
                           : tab_groups::STGTabsMenuModel::kLeaveGroupMenuItem)
          .Build();

  delete_or_leave_item->SetProperty(tab_groups::kSavedTabGroupGuidKey,
                                    std::make_unique<base::Uuid>(uuid));
  if (delete_text_override.has_value()) {
    delete_or_leave_item->SetProperty(
        AppMenuActionItem::kTextOverrideKey,
        std::make_unique<std::u16string>(delete_text_override.value()));
  }

  parent_item->AddChild(std::move(delete_or_leave_item));
  parent_item->AddChild(AppMenuActionItem::CreateDivider());
}

void TabGroupDynamicMenu::BuildTabGroupData(
    std::optional<tab_groups::SavedTabGroup> group,
    favicon::FaviconService* favicon_service,
    actions::ActionItem* parent_item) {
  auto header_item = AppMenuActionItem::CreateHeader(
      l10n_util::GetStringUTF16(IDS_TABS_TITLE_CXMENU),
      /*container_color=*/std::nullopt,
      tab_groups::STGTabsMenuModel::kTabsTitleItem);
  parent_item->AddChild(std::move(header_item));

  const auto& saved_tabs = group->saved_tabs();
  for (size_t i = 0; i < saved_tabs.size(); ++i) {
    const tab_groups::SavedTabGroupTab& tab = saved_tabs[i];
    std::u16string tab_title = tab_groups::TabGroupMenuUtils::GetMenuTextForTab(
        tab.title(), tab.url());
    ui::ImageModel tab_icon = favicon::GetDefaultFaviconModel(
        GetTabGroupBookmarkColorId(group->color()));
    GURL tab_url = tab.url();

    auto tab_builder = actions::ActionItem::Builder();
    tab_builder.SetText(ui::EscapeMenuLabelAmpersands(tab_title))
        .SetImage(tab_icon)
        .SetInvokeActionCallback(base::BindRepeating(
            [](base::WeakPtr<TabGroupDynamicMenu> self, GURL url,
               actions::ActionItem* item,
               actions::ActionInvocationContext context) {
              if (!self || !self->browser_window_interface_) {
                return;
              }
              tab_groups::TabGroupMenuAction action(
                  tab_groups::TabGroupMenuAction::Type::OPEN_URL, url);
              tab_groups::SavedTabGroupUtils::PerformTabGroupMenuAction(
                  action, tab_groups::TabGroupMenuContext::APP_MENU,
                  self->browser_window_interface_, nullptr);
            },
            GetWeakPtr(), tab_url));

    auto built_tab_action = std::move(tab_builder).Build();
    if (i == 0) {
      built_tab_action->SetProperty(views::kElementIdentifierKey,
                                    tab_groups::STGTabsMenuModel::kTab);
    }
    favicon_service->GetFaviconImageForPageURL(
        tab_url,
        base::BindOnce(&TabGroupDynamicMenu::OnFaviconDataAvailable,
                       weak_ptr_factory_.GetWeakPtr(),
                       built_tab_action->GetAsWeakPtr()),
        &cancelable_task_tracker_);

    parent_item->AddChild(std::move(built_tab_action));
  }
}

void TabGroupDynamicMenu::PerformTabGroupAction(
    tab_groups::TabGroupMenuAction::Type type,
    BrowserWindowInterface* bwi,
    actions::ActionItem* item,
    actions::ActionInvocationContext context) {
  if (!bwi || !item) {
    return;
  }
  base::Uuid* guid = item->GetProperty(tab_groups::kSavedTabGroupGuidKey);
  if (!guid || !guid->is_valid()) {
    return;
  }

  tab_groups::TabGroupMenuAction::Type final_type = type;

  // Find it we are the owner of the group we want to delete, if not we change
  // type to leave
  if (type == tab_groups::TabGroupMenuAction::Type::DELETE_GROUP) {
    bool is_owner = tab_groups::SavedTabGroupUtils::IsOwnerOfSharedTabGroup(
        bwi->GetProfile(), *guid);
    if (!is_owner) {
      final_type = tab_groups::TabGroupMenuAction::Type::LEAVE_GROUP;
    }
  }

  tab_groups::TabGroupMenuAction action(final_type, *guid);
  tab_groups::TabGroupSyncService* service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(bwi->GetProfile());
  tab_groups::SavedTabGroupUtils::PerformTabGroupMenuAction(
      action, tab_groups::TabGroupMenuContext::APP_MENU, bwi, service);
}
