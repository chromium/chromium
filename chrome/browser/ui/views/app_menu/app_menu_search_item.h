// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_APP_MENU_APP_MENU_SEARCH_ITEM_H_
#define CHROME_BROWSER_UI_VIEWS_APP_MENU_APP_MENU_SEARCH_ITEM_H_

#include <memory>
#include <optional>
#include <string>

#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/fuzzy_search/fuzzy_search_item.h"
#include "ui/base/models/image_model.h"

namespace actions {
class ActionItem;
class BaseAction;
}  // namespace actions

// Lightweight adapter class bridging an actions::BaseAction (or ActionItem) to
// the FuzzySearchItem interface used by FuzzyFinder.
class AppMenuSearchItem : public FuzzySearchItem {
 public:
  enum class Type {
    kAction,
    kBookmark,
    kTabGroup,
    kRecentTabs,
  };

  class Builder final {
   public:
    Builder();
    Builder(const Builder&) = delete;
    Builder& operator=(const Builder&) = delete;
    Builder(Builder&&) noexcept;
    Builder& operator=(Builder&&) noexcept;
    ~Builder();

    Builder& SetType(Type type);
    Builder& SetAction(actions::BaseAction* action);
    Builder& SetTitle(std::u16string title);
    Builder& SetSecondaryText(std::u16string secondary_text);
    Builder& SetIconOverride(ui::ImageModel icon_override);
    Builder& SetIsCheckable(bool is_checkable);
    Builder& SetSupportsMiddleClick(bool supports_middle_click);

    [[nodiscard]] std::unique_ptr<AppMenuSearchItem> Build();

   private:
    std::optional<Type> type_;
    raw_ptr<actions::BaseAction> action_ = nullptr;
    std::optional<std::u16string> title_;
    std::u16string secondary_text_;
    std::optional<ui::ImageModel> icon_override_;
    bool is_checkable_ = false;
    bool supports_middle_click_ = false;
  };

  AppMenuSearchItem();
  AppMenuSearchItem(const AppMenuSearchItem&) = delete;
  AppMenuSearchItem& operator=(const AppMenuSearchItem&) = delete;
  ~AppMenuSearchItem() override;

  // FuzzySearchItem:
  const std::u16string& GetTitle() const override;
  const std::u16string& GetSecondaryText() const override;
  base::span<const std::u16string> GetSynonyms() const override;
  double GetBonusWeight() const override;

  actions::ActionItem* GetActionItem() const { return action_item_.get(); }
  Type GetType() const { return type_; }
  const std::optional<ui::ImageModel>& GetIconOverride() const {
    return icon_override_;
  }
  // Whether the indexed menu row is a checkbox item (see
  // AppMenuActionItem::kIsCheckableKey).
  bool IsCheckable() const { return is_checkable_; }
  // Whether the indexed menu row supports middle-clicking (see
  // AppMenuActionItem::kSupportsMiddleClickKey).
  bool SupportsMiddleClick() const { return supports_middle_click_; }

  void SetType(Type type) { type_ = type; }
  void SetActionItem(actions::ActionItem* action_item);
  void SetTitle(std::u16string title) { title_ = std::move(title); }
  void SetSecondaryText(std::u16string secondary_text) {
    secondary_text_ = std::move(secondary_text);
  }
  void SetIconOverride(std::optional<ui::ImageModel> icon_override) {
    icon_override_ = std::move(icon_override);
  }
  void SetIsCheckable(bool is_checkable) { is_checkable_ = is_checkable; }
  void SetSupportsMiddleClick(bool supports_middle_click) {
    supports_middle_click_ = supports_middle_click;
  }

 private:
  Type type_;
  base::WeakPtr<actions::ActionItem> action_item_;
  std::u16string title_;
  std::u16string secondary_text_;
  std::optional<ui::ImageModel> icon_override_;
  bool is_checkable_ = false;
  bool supports_middle_click_ = false;
};

#endif  // CHROME_BROWSER_UI_VIEWS_APP_MENU_APP_MENU_SEARCH_ITEM_H_
