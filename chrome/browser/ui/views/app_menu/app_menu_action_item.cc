// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/app_menu/app_menu_action_item.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/ui/views/app_menu/app_menu_context_menu_delegate.h"
#include "chrome/browser/ui/views/app_menu/app_menu_drag_and_drop_delegate.h"
#include "ui/actions/action_id.h"
#include "ui/actions/actions.h"
#include "ui/base/class_property.h"
#include "ui/base/models/image_model.h"
#include "ui/base/models/menu_separator_types.h"
#include "ui/color/color_id.h"
#include "ui/gfx/range/range.h"
#include "ui/views/view_class_properties.h"

DEFINE_UI_CLASS_PROPERTY_TYPE(AppMenuActionItem::DisplayType)
DEFINE_UI_CLASS_PROPERTY_TYPE(AppMenuActionItem::ItemHeight)
DEFINE_UI_CLASS_PROPERTY_TYPE(AppMenuContextMenuDelegate*)
DEFINE_UI_CLASS_PROPERTY_TYPE(AppMenuDragAndDropDelegate*)
DEFINE_UI_CLASS_PROPERTY_TYPE(const base::Feature*)
DEFINE_UI_CLASS_PROPERTY_TYPE(std::vector<gfx::Range>*)
DEFINE_UI_CLASS_PROPERTY_TYPE(ui::ImageModel*)
DEFINE_UI_CLASS_PROPERTY_TYPE(ui::MenuSeparatorType)

DEFINE_UI_CLASS_PROPERTY_KEY(AppMenuActionItem::DisplayType,
                             kAppMenuDisplayTypeInternal,
                             AppMenuActionItem::DisplayType::kRow)

DEFINE_UI_CLASS_PROPERTY_KEY(ui::ColorId,
                             kAppMenuContainerColorInternal,
                             ui::kColorMenuBackground)

DEFINE_UI_CLASS_PROPERTY_KEY(ui::ColorId,
                             kAppMenuForegroundColorInternal,
                             ui::kColorMenuItemForeground)

DEFINE_UI_CLASS_PROPERTY_KEY(ui::MenuSeparatorType,
                             kAppMenuSeparatorInternal,
                             ui::NORMAL_SEPARATOR)

DEFINE_UI_CLASS_PROPERTY_KEY(bool, kAppMenuIsCheckableInternal, false)
DEFINE_UI_CLASS_PROPERTY_KEY(bool, kAppMenuIsSubmenuInternal, false)
DEFINE_UI_CLASS_PROPERTY_KEY(bool, kAppMenuSupportsMiddleClickInternal, false)
DEFINE_UI_CLASS_PROPERTY_KEY(AppMenuActionItem::ItemHeight,
                             kAppMenuItemHeightInternal,
                             AppMenuActionItem::ItemHeight::kCompact)
DEFINE_UI_CLASS_PROPERTY_KEY(const base::Feature*,
                             kAppMenuNewBadgeFeatureInternal,
                             nullptr)
DEFINE_UI_CLASS_PROPERTY_KEY(bool, kAppMenuIsAlertedInternal, false)
DEFINE_UI_CLASS_PROPERTY_KEY(int, kAppMenuActionParamInternal, -1)
DEFINE_UI_CLASS_PROPERTY_KEY(AppMenuContextMenuDelegate*,
                             kAppMenuContextMenuDelegateInternal,
                             nullptr)
DEFINE_UI_CLASS_PROPERTY_KEY(AppMenuDragAndDropDelegate*,
                             kAppMenuDragAndDropDelegateInternal,
                             nullptr)

DEFINE_OWNED_UI_CLASS_PROPERTY_KEY(std::u16string, kAppMenuTextOverrideInternal)
DEFINE_OWNED_UI_CLASS_PROPERTY_KEY(std::vector<gfx::Range>,
                                   kAppMenuHighlightRangesInternal)
DEFINE_OWNED_UI_CLASS_PROPERTY_KEY(ui::ImageModel, kAppMenuIconOverrideInternal)
DEFINE_OWNED_UI_CLASS_PROPERTY_KEY(ui::ImageModel, kAppMenuMinorIconInternal)
DEFINE_OWNED_UI_CLASS_PROPERTY_KEY(std::u16string, kAppMenuMinorTextInternal)
DEFINE_OWNED_UI_CLASS_PROPERTY_KEY(std::u16string,
                                   kAppMenuSecondaryTextInternal)
DEFINE_OWNED_UI_CLASS_PROPERTY_KEY(std::u16string,
                                   kAppMenuSearchContextInternal)
DEFINE_OWNED_UI_CLASS_PROPERTY_KEY(std::u16string, kAppMenuChipTextInternal)

const ui::ClassProperty<AppMenuActionItem::DisplayType>* const
    AppMenuActionItem::kDisplayTypeKey = kAppMenuDisplayTypeInternal;

const ui::ClassProperty<ui::ColorId>* const
    AppMenuActionItem::kContainerColorKey = kAppMenuContainerColorInternal;

const ui::ClassProperty<ui::ColorId>* const
    AppMenuActionItem::kForegroundColorKey = kAppMenuForegroundColorInternal;

const ui::ClassProperty<std::u16string*>* const
    AppMenuActionItem::kTextOverrideKey = kAppMenuTextOverrideInternal;

const ui::ClassProperty<std::vector<gfx::Range>*>* const
    AppMenuActionItem::kHighlightRangesKey = kAppMenuHighlightRangesInternal;

const ui::ClassProperty<ui::ImageModel*>* const
    AppMenuActionItem::kIconOverrideKey = kAppMenuIconOverrideInternal;

const ui::ClassProperty<ui::ImageModel*>* const
    AppMenuActionItem::kMinorIconKey = kAppMenuMinorIconInternal;

const ui::ClassProperty<std::u16string*>* const
    AppMenuActionItem::kMinorTextKey = kAppMenuMinorTextInternal;

const ui::ClassProperty<std::u16string*>* const
    AppMenuActionItem::kSecondaryTextKey = kAppMenuSecondaryTextInternal;

const ui::ClassProperty<std::u16string*>* const
    AppMenuActionItem::kSearchContextKey = kAppMenuSearchContextInternal;

const ui::ClassProperty<ui::MenuSeparatorType>* const
    AppMenuActionItem::kSeparatorKey = kAppMenuSeparatorInternal;

const ui::ClassProperty<std::u16string*>* const
    AppMenuActionItem::kChipTextKey = kAppMenuChipTextInternal;

const ui::ClassProperty<bool>* const AppMenuActionItem::kIsCheckableKey =
    kAppMenuIsCheckableInternal;

const ui::ClassProperty<bool>* const AppMenuActionItem::kIsSubmenuKey =
    kAppMenuIsSubmenuInternal;

const ui::ClassProperty<bool>* const
    AppMenuActionItem::kSupportsMiddleClickKey =
        kAppMenuSupportsMiddleClickInternal;

const ui::ClassProperty<AppMenuActionItem::ItemHeight>* const
    AppMenuActionItem::kItemHeightKey = kAppMenuItemHeightInternal;

const ui::ClassProperty<const base::Feature*>* const
    AppMenuActionItem::kNewBadgeFeatureKey = kAppMenuNewBadgeFeatureInternal;

const ui::ClassProperty<bool>* const AppMenuActionItem::kIsAlertedKey =
    kAppMenuIsAlertedInternal;

const ui::ClassProperty<int>* const AppMenuActionItem::kActionParamKey =
    kAppMenuActionParamInternal;

const ui::ClassProperty<AppMenuContextMenuDelegate*>* const
    AppMenuActionItem::kContextMenuDelegateKey =
        kAppMenuContextMenuDelegateInternal;

const ui::ClassProperty<AppMenuDragAndDropDelegate*>* const
    AppMenuActionItem::kDragAndDropDelegateKey =
        kAppMenuDragAndDropDelegateInternal;

std::unique_ptr<actions::IndirectActionItem> AppMenuActionItem::CreateIndirect(
    actions::ActionId action_id,
    actions::ActionItem* scope,
    ActionParams params) {
  actions::ActionItem* action =
      actions::ActionManager::Get().FindAction(action_id, scope);
  if (!action) {
    return nullptr;
  }

  auto item = std::make_unique<actions::IndirectActionItem>(action);

  item->SetProperty(kDisplayTypeKey,
                    params.display_type.value_or(DisplayType::kRow));

  if (params.container_color.has_value()) {
    item->SetProperty(kContainerColorKey, params.container_color.value());
  }

  if (params.foreground_color.has_value()) {
    item->SetProperty(kForegroundColorKey, params.foreground_color.value());
  }

  if (params.is_checkable.has_value()) {
    item->SetProperty(kIsCheckableKey, params.is_checkable.value());
  }

  item->SetProperty(kItemHeightKey,
                    params.item_height.value_or(ItemHeight::kCompact));

  item->SetProperty(kNewBadgeFeatureKey, params.new_badge_feature.get());

  if (params.element_id) {
    item->SetProperty(views::kElementIdentifierKey, params.element_id);
  }

  if (params.is_alerted.has_value()) {
    item->SetProperty(kIsAlertedKey, params.is_alerted.value());
  }

  if (params.is_submenu.has_value()) {
    item->SetProperty(kIsSubmenuKey, params.is_submenu.value());
  }

  if (params.text_override.has_value()) {
    item->SetProperty(kTextOverrideKey, std::make_unique<std::u16string>(
                                            params.text_override.value()));
  }

  if (params.icon_override.has_value()) {
    item->SetProperty(kIconOverrideKey, std::make_unique<ui::ImageModel>(
                                            params.icon_override.value()));
  }

  if (params.minor_text.has_value()) {
    item->SetProperty(kMinorTextKey, std::make_unique<std::u16string>(
                                         params.minor_text.value()));
  }

  if (params.secondary_text.has_value()) {
    item->SetProperty(kSecondaryTextKey, std::make_unique<std::u16string>(
                                             params.secondary_text.value()));
  }

  if (params.chip_text.has_value()) {
    item->SetProperty(kChipTextKey, std::make_unique<std::u16string>(
                                        params.chip_text.value()));
  }

  if (params.action_param.has_value()) {
    item->SetProperty(kActionParamKey, params.action_param.value());
  }

  return item;
}

std::unique_ptr<actions::ActionItem> AppMenuActionItem::CreateHeader(
    std::u16string text,
    std::optional<ui::ColorId> container_color,
    ui::ElementIdentifier element_id) {
  auto header_item = actions::ActionItem::Builder().SetText(text).Build();

  header_item->SetProperty(kDisplayTypeKey, DisplayType::kHeader);

  if (container_color.has_value()) {
    header_item->SetProperty(kContainerColorKey, container_color.value());
  }

  if (element_id) {
    header_item->SetProperty(views::kElementIdentifierKey, element_id);
  }

  return header_item;
}

std::unique_ptr<actions::ActionItem> AppMenuActionItem::CreateDivider(
    ui::MenuSeparatorType separator_type) {
  auto item = actions::ActionItem::Builder().Build();
  item->SetProperty(kDisplayTypeKey, DisplayType::kDivider);
  item->SetProperty(kSeparatorKey, separator_type);
  return item;
}
