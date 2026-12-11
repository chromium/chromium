// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/bookmarks/saved_tab_groups/saved_tab_group_everything_menu.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_metrics.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_utils.h"
#include "chrome/browser/ui/tabs/tab_group_theme.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/bookmarks/saved_tab_groups/saved_tab_group_tabs_menu_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/toolbar/app_menu.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "components/prefs/pref_service.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/tab_groups/tab_group_id.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/favicon_size.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/menu/menu_model_adapter.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/menu_types.h"
#include "ui/views/widget/widget.h"

namespace {
constexpr int kUIUpdateIconSize = 16;

// TODO(pengchaocai): Explore a generic command id solution if there are more
// use cases than app menu.
constexpr int kMinCommandId = AppMenuModel::kMinTabGroupsCommandId;
constexpr int kGap = AppMenuModel::kNumUnboundedMenuTypes;

void AddModelToParent(ui::MenuModel* model, views::MenuItemView* parent) {
  for (size_t i = 0, max = model->GetItemCount(); i < max; ++i) {
    views::MenuModelAdapter::AppendMenuItemFromModel(model, i, parent,
                                                     model->GetCommandIdAt(i));
  }
}
}  // namespace

namespace tab_groups {

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(STGEverythingMenu, kCreateNewTabGroup);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(STGEverythingMenu, kTabGroup);

// Provides the ui::MenuModelDelegate implementation for the sub menu
class STGEverythingMenu::AppMenuSubMenuModelDelegate
    : public ui::MenuModelDelegate,
      public views::ViewObserver {
 public:
  AppMenuSubMenuModelDelegate(ui::MenuModel* model,
                              views::MenuItemView* menu_item)
      : model_(model), menu_item_(menu_item) {
    model_->SetMenuModelDelegate(this);
    menu_item_->GetSubmenu()->AddObserver(this);
  }

  AppMenuSubMenuModelDelegate(const AppMenuSubMenuModelDelegate&) = delete;
  AppMenuSubMenuModelDelegate& operator=(const AppMenuSubMenuModelDelegate&) =
      delete;

  ~AppMenuSubMenuModelDelegate() override {
    if (menu_item_) {
      menu_item_->GetSubmenu()->RemoveObserver(this);
    }
    if (model_) {
      model_->SetMenuModelDelegate(nullptr);
    }
  }

  // ui::MenuModelDelegate implementation:
  void OnIconChanged(int command_id) override {
    ui::MenuModel* model = model_;
    size_t index;
    model_->GetModelAndIndexForCommandId(command_id, &model, &index);
    views::MenuItemView* item = menu_item_->GetMenuItemByID(command_id);
    CHECK(item);
    item->SetIcon(model->GetIconAt(index));
  }

  void OnMenuClearingDelegate() override { model_ = nullptr; }

  // views::ViewObserver implementation:
  void OnViewIsDeleting(views::View* observed_view) override {
    if (model_) {
      model_->SetMenuModelDelegate(nullptr);
    }
    observed_view->RemoveObserver(this);
    menu_item_ = nullptr;
  }

 private:
  raw_ptr<ui::MenuModel> model_;
  raw_ptr<views::MenuItemView> menu_item_;
};

STGEverythingMenu::STGEverythingMenu(views::MenuButtonController* controller,
                                     BrowserWindowInterface* browser,
                                     MenuContext menu_context)
    : menu_button_controller_(controller),
      browser_(browser),
      widget_(browser->GetWindow()
                  ? views::Widget::GetWidgetForNativeWindow(
                        browser->GetWindow()->GetNativeWindow())
                  : nullptr),
      menu_context_(menu_context) {}

int STGEverythingMenu::GenerateTabGroupCommandID(int idx_in_sorted_tab_groups) {
  latest_tab_group_command_id_ =
      kMinCommandId + kGap * idx_in_sorted_tab_groups;
  return latest_tab_group_command_id_;
}

base::Uuid STGEverythingMenu::GetTabGroupIdFromCommandId(int command_id) {
  // Check if the command id is in the range of tab group commands and matches
  // the expected gap.
  if (command_id < kMinCommandId || (command_id - kMinCommandId) % kGap != 0) {
    return base::Uuid();
  }

  const size_t idx_in_sorted_tab_group = (command_id - kMinCommandId) / kGap;
  // Verify the index is within the bounds of the current sorted tab groups
  // to prevent out-of-bounds access if the model has changed.
  if (idx_in_sorted_tab_group >= sorted_non_empty_tab_groups_.size()) {
    return base::Uuid();
  }

  return sorted_non_empty_tab_groups_[idx_in_sorted_tab_group];
}



std::unique_ptr<ui::SimpleMenuModel> STGEverythingMenu::CreateMenuModel(
    TabGroupSyncService* tab_group_service) {
  auto menu_model = std::make_unique<ui::SimpleMenuModel>(this);
  menu_model->AddItemWithIcon(
      IDC_CREATE_NEW_TAB_GROUP,
      l10n_util::GetStringUTF16(IDS_CREATE_NEW_TAB_GROUP),
      ui::ImageModel::FromVectorIcon(features::IsRoundedIconsEnabled()
                                         ? kLibraryAddIcon
                                         : kCreateNewTabGroupOldIcon,
                                     ui::kColorMenuIcon, kUIUpdateIconSize));
  menu_model->SetElementIdentifierAt(
      menu_model->GetIndexOfCommandId(IDC_CREATE_NEW_TAB_GROUP).value(),
      kCreateNewTabGroup);

  if (!tab_group_service) {
    sorted_non_empty_tab_groups_.clear();
    return menu_model;
  }

  if (!tab_group_service->GetAllGroups().empty()) {
    menu_model->AddSeparator(ui::NORMAL_SEPARATOR);
  }

  sorted_non_empty_tab_groups_ =
      TabGroupMenuUtils::GetGroupsForDisplaySortedByCreationTime(
          tab_group_service);

  const ui::ColorProvider* color_provider = nullptr;
  if (BrowserWindow* const browser_window =
          BrowserWindow::FromBrowser(browser_)) {
    color_provider = browser_window->GetColorProvider();
  } else if (widget_) {
    color_provider = widget_->GetColorProvider();
  }
  for (size_t i = 0; i < sorted_non_empty_tab_groups_.size(); ++i) {
    const std::optional<SavedTabGroup> tab_group =
        tab_group_service->GetGroup(sorted_non_empty_tab_groups_[i]);
    // In case any tab group gets deleted while creating the model.
    if (!tab_group) {
      continue;
    }
    const auto color_id = GetTabGroupDialogColorId(tab_group->color());
    const auto group_icon =
        color_provider
            ? ui::ImageModel::FromVectorIcon(
                  features::IsRoundedIconsEnabled() ? kCircleFilledIcon
                                                    : kTabGroupOldIcon,
                  color_provider->GetColor(color_id), gfx::kFaviconSize)
            : ui::ImageModel::FromVectorIcon(features::IsRoundedIconsEnabled()
                                                 ? kCircleFilledIcon
                                                 : kTabGroupOldIcon,
                                             color_id, gfx::kFaviconSize);
    auto title = tab_groups::TabGroupMenuUtils::GetMenuTextForGroup(
        tab_group->title(), tab_group->saved_tabs().size());
    // For saved tab group items, use the indice in `sorted_tab_groups_` as the
    // command ids.
    const int command_id = GenerateTabGroupCommandID(i);

    // Tab group items in the app menu have submenus but the Everything button
    // in bookmarks bar has normal tab groups items which show context menus
    // with right click.
    if (ShouldShowSubmenu()) {
      menu_model->AddSubMenuWithIcon(command_id, title, nullptr, group_icon);
    } else {
      menu_model->AddItemWithIcon(command_id, title, group_icon);
    }

    std::optional<int> index = menu_model->GetIndexOfCommandId(command_id);
    CHECK(index);

    menu_model->SetMayHaveMnemonicsAt(index.value(), false);

    if (tab_group->is_shared_tab_group()) {
      menu_model->SetMinorIcon(
          index.value(),
          ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kGroupCustomIcon
                                                : kPeopleGroupOldIcon,
              ui::kColorMenuIcon, ui::SimpleMenuModel::kDefaultIconSize));
    }

    std::u16string shared_state =
        tab_group->is_shared_tab_group()
            ? l10n_util::GetStringUTF16(IDS_SAVED_GROUP_AX_LABEL_SHARED)
            : u"";
    std::u16string open_state =
        tab_group->local_group_id().has_value()
            ? l10n_util::GetStringUTF16(IDS_SAVED_GROUP_AX_LABEL_OPENED)
            : l10n_util::GetStringUTF16(IDS_SAVED_GROUP_AX_LABEL_CLOSED);
    menu_model->SetAccessibleNameAt(
        index.value(),
        l10n_util::GetStringFUTF16(IDS_GROUP_AX_LABEL_GROUP_MENU_ITEM_FORMAT,
                                   shared_state, title, open_state));

    // Set the first tab group item with element id `kTabGroup`.
    if (i == 0) {
      menu_model->SetElementIdentifierAt(index.value(), kTabGroup);
    }
  }
  return menu_model;
}

int STGEverythingMenu::GetAndIncrementLatestCommandId() {
  return latest_tab_group_command_id_ += kGap;
}

bool STGEverythingMenu::ShouldEnableCommand(int command_id) {
  if (latest_group_id_ &&
      tabs_models_[latest_group_id_.value()]->HasCommandId(command_id)) {
    return tabs_models_[latest_group_id_.value()]->IsCommandIdEnabled(
        command_id);
  }
  return true;
}

void STGEverythingMenu::PopulateTabGroupSubMenu(views::MenuItemView* parent) {
  base::Uuid group_id =
      GetTabGroupIdFromCommandId(/*command_id=*/parent->GetCommand());
  if (!group_id.is_valid()) {
    return;
  }

  saved_tab_groups::metrics::RecordTabGroupContextMenuAccessed(
      saved_tab_groups::metrics::SavedTabGroupOpenedSubmenuDesktop::kAppMenu);

  if (latest_group_id_ == group_id) {
    return;
  }

  latest_group_id_ = group_id;

  submenu_delegate_ = std::make_unique<AppMenuSubMenuModelDelegate>(
      tabs_models_[group_id].get(), parent);

  if (!parent->HasSubmenu() || parent->GetSubmenu()->children().empty()) {
    AddModelToParent(tabs_models_[group_id].get(), parent);
  }
}

void STGEverythingMenu::PopulateMenu(views::MenuItemView* parent) {
  if (!groups_model_) {
    TabGroupSyncService* tab_group_service =
        tab_groups::TabGroupSyncServiceFactory::GetForProfile(
            browser_->GetProfile());

    // Only recreate the model if we have to.
    groups_model_ = CreateMenuModel(tab_group_service);

    for (const auto& group_guid : sorted_non_empty_tab_groups_) {
      const std::optional<SavedTabGroup> tab_group =
          tab_group_service->GetGroup(group_guid);

      auto tabs_model = std::make_unique<STGTabsMenuModel>(
          this, browser_,
          menu_context_ == MenuContext::kAppMenu
              ? TabGroupMenuContext::APP_MENU
              : TabGroupMenuContext::SAVED_TAB_GROUP_EVERYTHING_MENU);

      tabs_model->Build(tab_group.value(),
                        base::BindRepeating(
                            &STGEverythingMenu::GetAndIncrementLatestCommandId,
                            base::Unretained(this)));

      tabs_models_.emplace(group_guid, std::move(tabs_model));
    }

    AddModelToParent(groups_model_.get(), parent);
    latest_group_id_ = std::nullopt;
  }
}

void STGEverythingMenu::RunMenu() {
  auto root = std::make_unique<views::MenuItemView>(this);
  PopulateMenu(root.get());

  if (BrowserView* browser_view =
          BrowserView::GetBrowserViewForBrowser(browser_);
      browser_view && browser_view->tab_strip_view()) {
    expand_on_hover_lock_ =
        browser_view->tab_strip_view()->GetExpandOnHoverLock(
            ExpandOnHoverLockType::kKeepCurrentState);
  }

  menu_runner_ = std::make_unique<views::MenuRunner>(
      std::move(root), views::MenuRunner::HAS_MNEMONICS);
  base::WeakPtr<STGEverythingMenu> weak_this = weak_ptr_factory_.GetWeakPtr();
  menu_runner_->RunMenuAt(
      widget_, menu_button_controller_,
      menu_button_controller_->button()->GetAnchorBoundsInScreen(),
      views::MenuAnchorPosition::kTopLeft, ui::mojom::MenuSourceType::kNone);
  if (weak_this && !IsShowing()) {
    expand_on_hover_lock_.reset();
  }
}

void STGEverythingMenu::RunMenuAt(views::Widget* parent_widget,
                                  const gfx::Rect& screen_bounds,
                                  base::OnceClosure on_closed) {
  views::Widget* const target_widget =
      parent_widget ? parent_widget : widget_.get();
  if (IsShowing() || !target_widget) {
    if (on_closed) {
      std::move(on_closed).Run();
    }
    return;
  }

  const bool is_vertical = menu_context_ == MenuContext::kVerticalTabStrip;
  base::RecordAction(base::UserMetricsAction(
      is_vertical
          ? "TabGroups_SavedTabGroups_EverythingButtonPressed_Vertical"
          : "TabGroups_SavedTabGroups_EverythingButtonPressed_Horizontal"));
  if (is_vertical) {
    if (PrefService* const prefs = browser_->GetProfile()->GetPrefs()) {
      prefs->SetTime(prefs::kVerticalTabsEverythingMenuLastPressed,
                     base::Time::Now());
    }
  }

  on_menu_closed_callback_ = std::move(on_closed);
  widget_ = target_widget;

  // Reset any cached menu models from a previous run so PopulateMenu()
  // populates the new root MenuItemView with up-to-date saved tab groups.
  context_menu_runner_.reset();
  submenu_delegate_.reset();
  tabs_models_.clear();
  groups_model_.reset();
  sorted_non_empty_tab_groups_.clear();
  latest_tab_group_command_id_ = -1;
  latest_group_id_.reset();

  auto root = std::make_unique<views::MenuItemView>(this);
  PopulateMenu(root.get());

  if (BrowserView* browser_view =
          BrowserView::GetBrowserViewForBrowser(browser_);
      browser_view && browser_view->tab_strip_view()) {
    expand_on_hover_lock_ =
        browser_view->tab_strip_view()->GetExpandOnHoverLock(
            ExpandOnHoverLockType::kKeepCurrentState);
  }

  menu_runner_ = std::make_unique<views::MenuRunner>(
      std::move(root), views::MenuRunner::HAS_MNEMONICS);
  base::WeakPtr<STGEverythingMenu> weak_this = weak_ptr_factory_.GetWeakPtr();
  menu_runner_->RunMenuAt(widget_, /*button_controller=*/nullptr, screen_bounds,
                          views::MenuAnchorPosition::kTopLeft,
                          ui::mojom::MenuSourceType::kNone);
  if (weak_this && !IsShowing()) {
    expand_on_hover_lock_.reset();
    if (on_menu_closed_callback_) {
      std::move(on_menu_closed_callback_).Run();
    }
  }
}

bool STGEverythingMenu::ShouldShowSubmenu() {
  switch (menu_context_) {
    case MenuContext::kAppMenu:
      return true;
    case MenuContext::kSavedTabGroupBar:
    case MenuContext::kVerticalTabStrip:
      return false;
  }
}

void STGEverythingMenu::ExecuteCommand(int command_id, int event_flags) {
  // Search through all tab models to find the one that handles this command.
  // This is more robust than relying on latest_group_id_, which may be null
  // or out of sync.
  for (const auto& [group_id, model] : tabs_models_) {
    if (model->HasCommandId(command_id)) {
      model->ExecuteCommand(command_id, event_flags);
      return;
    }
  }

  if (command_id == IDC_CREATE_NEW_TAB_GROUP) {
    switch (menu_context_) {
      case MenuContext::kAppMenu:
        base::RecordAction(base::UserMetricsAction(
            "TabGroups_SavedTabGroups_"
            "CreateNewGroupTriggeredFromTabGroupsAppMenu"));
        break;

      case MenuContext::kSavedTabGroupBar:
        base::RecordAction(
            base::UserMetricsAction("TabGroups_SavedTabGroups_"
                                    "CreateNewGroupTriggeredFromEverythingMenu_"
                                    "2"));
        break;

      case MenuContext::kVerticalTabStrip:
        base::RecordAction(
            base::UserMetricsAction("TabGroups_SavedTabGroups_"
                                    "CreateNewGroupTriggeredFromVerticalTabs"));

        break;
    }

    chrome::BrowserCommandController::From(browser_)->ExecuteCommand(
        command_id);
  } else {
    const auto group_id = GetTabGroupIdFromCommandId(command_id);
    if (!group_id.is_valid()) {
      return;
    }

    base::RecordAction(base::UserMetricsAction(
        "TabGroups_SavedTabGroups_OpenedFromEverythingMenu_2"));
    TabGroupMenuAction action{TabGroupMenuAction::Type::OPEN_IN_BROWSER,
                              group_id};
    SavedTabGroupUtils::PerformTabGroupMenuAction(
        action,
        menu_context_ == MenuContext::kAppMenu
            ? TabGroupMenuContext::APP_MENU
            : TabGroupMenuContext::SAVED_TAB_GROUP_EVERYTHING_MENU,
        browser_,
        tab_groups::TabGroupSyncServiceFactory::GetForProfile(
            browser_->GetProfile()));
  }
}

bool STGEverythingMenu::ShowContextMenu(views::MenuItemView* source,
                                        int command_id,
                                        const gfx::Point& p,
                                        ui::mojom::MenuSourceType source_type) {
  if (command_id == IDC_CREATE_NEW_TAB_GROUP) {
    return false;
  }

  if (ShouldShowSubmenu()) {
    // If we have tab group submenus enabled, they will show the context menu
    // on hover. We don't need to show it on right click again.
    return false;
  }
  base::RecordAction(base::UserMetricsAction(
      "TabGroups_SavedTabGroups_ContextMenuTriggeredFromEverythingMenu"));
  const base::Uuid group_id = GetTabGroupIdFromCommandId(command_id);
  if (!group_id.is_valid()) {
    return false;
  }

  latest_group_id_ = group_id;

  context_menu_runner_ = std::make_unique<views::MenuRunner>(
      tabs_models_[group_id].get(),
      views::MenuRunner::CONTEXT_MENU | views::MenuRunner::IS_NESTED);

  saved_tab_groups::metrics::RecordTabGroupContextMenuAccessed(
      saved_tab_groups::metrics::SavedTabGroupOpenedSubmenuDesktop::
          kEverythingMenu);
  context_menu_runner_->RunMenuAt(
      widget_, /*button_controller=*/nullptr, gfx::Rect(p, gfx::Size()),
      views::MenuAnchorPosition::kTopLeft, source_type);
  return true;
}

bool STGEverythingMenu::GetAccelerator(int id,
                                       ui::Accelerator* accelerator) const {
  if (id == IDC_CREATE_NEW_TAB_GROUP) {
    if (BrowserWindow* const browser_window =
            BrowserWindow::FromBrowser(browser_)) {
      if (ui::AcceleratorProvider* const provider =
              browser_window->GetAcceleratorProvider()) {
        return provider->GetAcceleratorForCommandId(id, accelerator);
      }
    }
  }

  return false;
}

void STGEverythingMenu::WillShowMenu(views::MenuItemView* menu) {
  // This works because the only submenus in the everything menu are
  // for the tab group items. Will need to change if we add
  // more unbounded submenus to the everything menu.
  if (menu_context_ == MenuContext::kAppMenu &&
      menu->GetCommand() >= kMinCommandId) {
    PopulateTabGroupSubMenu(menu);
  }
}

void STGEverythingMenu::OnMenuClosed(views::MenuItemView* menu) {
  expand_on_hover_lock_.reset();
  if (on_menu_closed_callback_) {
    std::move(on_menu_closed_callback_).Run();
  }
}

STGEverythingMenu::~STGEverythingMenu() = default;

}  // namespace tab_groups
