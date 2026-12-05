// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_APP_MENU_APP_MENU_SEARCH_BAR_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_APP_MENU_APP_MENU_SEARCH_BAR_VIEW_H_

#include <string_view>

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/layout/box_layout_view.h"

// Search bar placed at the top of the Block Style ChroMenu: a search field
// above a full-width separator.
class AppMenuSearchBarView : public views::BoxLayoutView {
  METADATA_HEADER(AppMenuSearchBarView, views::BoxLayoutView)

 public:
  static constexpr ui::ElementIdentifier kSearchFieldElementId =
      kAppMenuSearchFieldElementId;
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kSearchIconElementId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kClearButtonElementId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kSeparatorElementId);

  AppMenuSearchBarView();
  AppMenuSearchBarView(const AppMenuSearchBarView&) = delete;
  AppMenuSearchBarView& operator=(const AppMenuSearchBarView&) = delete;
  ~AppMenuSearchBarView() override;

  std::u16string_view GetText() const;
  void SetText(std::u16string_view text);
  bool was_focused() const;
  bool was_focused_by_pointer() const;
  // Runs `callback` once per change of the query, after the change is
  // complete.
  [[nodiscard]] base::CallbackListSubscription AddQueryChangedCallback(
      base::RepeatingClosure callback);

 private:
  // The textfield, with the focus and key handling it needs inside the menu.
  class SearchField;

  raw_ptr<SearchField> search_field_ = nullptr;
};

#endif  // CHROME_BROWSER_UI_VIEWS_APP_MENU_APP_MENU_SEARCH_BAR_VIEW_H_
