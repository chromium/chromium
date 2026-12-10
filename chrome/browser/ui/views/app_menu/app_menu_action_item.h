// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_APP_MENU_APP_MENU_ACTION_ITEM_H_
#define CHROME_BROWSER_UI_VIEWS_APP_MENU_APP_MENU_ACTION_ITEM_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "ui/actions/action_id.h"
#include "ui/actions/actions.h"
#include "ui/base/class_property.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/models/image_model.h"
#include "ui/base/models/menu_separator_types.h"
#include "ui/color/color_id.h"
#include "ui/gfx/range/range.h"

class AppMenuContextMenuDelegate;
class AppMenuDragAndDropDelegate;

// Defines action item display types, class properties, and factory functions
// used across the app menu.
class AppMenuActionItem {
 public:
  enum class DisplayType {
    // Searchable Types. Containers (kBlock, kCustom, kFooter, kSection) are
    // traversed so their child actions are indexed.
    kBlock,
    kCustom,
    kFooter,
    kRow,
    kSection,

    // Non-searchable Types
    kDivider,
    kHeader,
    kLabel,
    kNotification,
    kSearch,

    // Exclusive boundary marker for searchable types.
    // Any type with a value < kMaxSearchable is searchable.
    kMaxSearchable = kDivider,
  };

  enum class ItemHeight {
    kCompact,
    kMedium,
    kLarge,
    kExtraLarge,
    kExpanded,
  };

  struct ActionParams {
    std::optional<DisplayType> display_type;
    std::optional<ui::ColorId> container_color;
    std::optional<ui::ColorId> foreground_color;
    std::optional<std::u16string> text_override;
    std::optional<ui::ImageModel> icon_override;
    std::optional<std::u16string> chip_text;
    std::optional<bool> is_checkable;
    std::optional<ItemHeight> item_height;
    std::optional<std::u16string> minor_text;
    std::optional<std::u16string> secondary_text;
    std::optional<int> action_param;
    raw_ptr<const base::Feature> new_badge_feature;
    ui::ElementIdentifier element_id;
    std::optional<bool> is_alerted;
    std::optional<bool> is_submenu;
  };

  static const ui::ClassProperty<DisplayType>* const kDisplayTypeKey;
  static const ui::ClassProperty<ui::ColorId>* const kContainerColorKey;
  static const ui::ClassProperty<ui::ColorId>* const kForegroundColorKey;
  static const ui::ClassProperty<std::u16string*>* const kTextOverrideKey;
  static const ui::ClassProperty<std::vector<gfx::Range>*>* const
      kHighlightRangesKey;
  static const ui::ClassProperty<ui::ImageModel*>* const kIconOverrideKey;
  static const ui::ClassProperty<ui::ImageModel*>* const kMinorIconKey;
  static const ui::ClassProperty<std::u16string*>* const kMinorTextKey;
  static const ui::ClassProperty<std::u16string*>* const kSecondaryTextKey;
  static const ui::ClassProperty<std::u16string*>* const kSearchContextKey;
  static const ui::ClassProperty<ui::MenuSeparatorType>* const kSeparatorKey;
  static const ui::ClassProperty<std::u16string*>* const kChipTextKey;
  static const ui::ClassProperty<bool>* const kIsCheckableKey;
  static const ui::ClassProperty<bool>* const kIsSubmenuKey;
  static const ui::ClassProperty<bool>* const kSupportsMiddleClickKey;
  static const ui::ClassProperty<ItemHeight>* const kItemHeightKey;
  static const ui::ClassProperty<const base::Feature*>* const
      kNewBadgeFeatureKey;
  static const ui::ClassProperty<bool>* const kIsAlertedKey;
  static const ui::ClassProperty<int>* const kActionParamKey;
  static const ui::ClassProperty<AppMenuContextMenuDelegate*>* const
      kContextMenuDelegateKey;
  static const ui::ClassProperty<AppMenuDragAndDropDelegate*>* const
      kDragAndDropDelegateKey;

  AppMenuActionItem() = delete;
  AppMenuActionItem(const AppMenuActionItem&) = delete;
  AppMenuActionItem& operator=(const AppMenuActionItem&) = delete;

  // Creates the Indirect Action Item which is the basis for the app menu in
  // order to preserve hierarchy in action items.
  static std::unique_ptr<actions::IndirectActionItem> CreateIndirect(
      actions::ActionId action_id,
      actions::ActionItem* scope,
      ActionParams params = {});

  // Creates the Action Item for the headers of each section in the app menu.
  static std::unique_ptr<actions::ActionItem> CreateHeader(
      std::u16string text,
      std::optional<ui::ColorId> container_color = std::nullopt,
      ui::ElementIdentifier element_id = ui::ElementIdentifier());

  static std::unique_ptr<actions::ActionItem> CreateDivider(
      ui::MenuSeparatorType separator_type =
          ui::MenuSeparatorType::NORMAL_SEPARATOR);
};

DECLARE_UI_CLASS_PROPERTY_TYPE(AppMenuActionItem::DisplayType)
DECLARE_UI_CLASS_PROPERTY_TYPE(AppMenuActionItem::ItemHeight)
DECLARE_UI_CLASS_PROPERTY_TYPE(AppMenuContextMenuDelegate*)
DECLARE_UI_CLASS_PROPERTY_TYPE(AppMenuDragAndDropDelegate*)
DECLARE_UI_CLASS_PROPERTY_TYPE(const base::Feature*)
DECLARE_UI_CLASS_PROPERTY_TYPE(std::vector<gfx::Range>*)
DECLARE_UI_CLASS_PROPERTY_TYPE(ui::ImageModel*)
DECLARE_UI_CLASS_PROPERTY_TYPE(ui::MenuSeparatorType)

#endif  // CHROME_BROWSER_UI_VIEWS_APP_MENU_APP_MENU_ACTION_ITEM_H_
