// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/app_menu/app_menu_search_item.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/containers/span.h"
#include "ui/actions/actions.h"

AppMenuSearchItem::Builder::Builder() = default;
AppMenuSearchItem::Builder::Builder(Builder&&) noexcept = default;
AppMenuSearchItem::Builder& AppMenuSearchItem::Builder::operator=(
    Builder&&) noexcept = default;
AppMenuSearchItem::Builder::~Builder() = default;

AppMenuSearchItem::Builder& AppMenuSearchItem::Builder::SetType(Type type) {
  type_ = type;
  return *this;
}

AppMenuSearchItem::Builder& AppMenuSearchItem::Builder::SetAction(
    actions::BaseAction* action) {
  action_ = action;
  return *this;
}

AppMenuSearchItem::Builder& AppMenuSearchItem::Builder::SetTitle(
    std::u16string title) {
  title_ = std::move(title);
  return *this;
}

AppMenuSearchItem::Builder& AppMenuSearchItem::Builder::SetSecondaryText(
    std::u16string secondary_text) {
  secondary_text_ = std::move(secondary_text);
  return *this;
}

AppMenuSearchItem::Builder& AppMenuSearchItem::Builder::SetIconOverride(
    ui::ImageModel icon_override) {
  icon_override_ = std::move(icon_override);
  return *this;
}

AppMenuSearchItem::Builder& AppMenuSearchItem::Builder::SetIsCheckable(
    bool is_checkable) {
  is_checkable_ = is_checkable;
  return *this;
}

AppMenuSearchItem::Builder& AppMenuSearchItem::Builder::SetSupportsMiddleClick(
    bool supports_middle_click) {
  supports_middle_click_ = supports_middle_click;
  return *this;
}

std::unique_ptr<AppMenuSearchItem> AppMenuSearchItem::Builder::Build() {
  CHECK(type_.has_value());
  CHECK(action_);
  CHECK(title_.has_value());

  actions::ActionItem* action_item = action_->GetActionItem();
  CHECK(action_item);

  auto search_item = std::make_unique<AppMenuSearchItem>();
  search_item->SetType(*type_);
  search_item->SetActionItem(action_item);
  search_item->SetTitle(std::move(*title_));
  search_item->SetSecondaryText(std::move(secondary_text_));
  search_item->SetIconOverride(std::move(icon_override_));
  search_item->SetIsCheckable(is_checkable_);
  search_item->SetSupportsMiddleClick(supports_middle_click_);
  return search_item;
}

AppMenuSearchItem::AppMenuSearchItem() = default;

AppMenuSearchItem::~AppMenuSearchItem() = default;

void AppMenuSearchItem::SetActionItem(actions::ActionItem* action_item) {
  action_item_ = action_item ? action_item->GetAsWeakPtr() : nullptr;
}

const std::u16string& AppMenuSearchItem::GetTitle() const {
  return title_;
}

const std::u16string& AppMenuSearchItem::GetSecondaryText() const {
  return secondary_text_;
}

base::span<const std::u16string> AppMenuSearchItem::GetSynonyms() const {
  return action_item_ ? action_item_->GetSynonyms()
                      : base::span<const std::u16string>();
}

double AppMenuSearchItem::GetBonusWeight() const {
  return 0.0;
}
