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

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(WrenchMenuSearchFocusSource)
enum class WrenchMenuSearchFocusSource {
  kMouseOrTouch = 0,
  kKeyboard = 1,
  kMaxValue = kKeyboard,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ui/enums.xml:WrenchMenuSearchFocusSource)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(WrenchMenuSearchClearMethod)
enum class WrenchMenuSearchClearMethod {
  kClearButton = 0,
  kEscapeKey = 1,
  kBackspaceOrEdit = 2,
  kMaxValue = kBackspaceOrEdit,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ui/enums.xml:WrenchMenuSearchClearMethod)

// Search bar placed at the top of the Block Style ChroMenu: a search field
// above a full-width separator.
class AppMenuSearchBarView : public views::BoxLayoutView {
  METADATA_HEADER(AppMenuSearchBarView, views::BoxLayoutView)

 public:
  static constexpr size_t kMaxQueryLength = 256;

  // Truncates `text` to at most `kMaxQueryLength` UTF-16 code units without
  // splitting a surrogate pair.
  static std::u16string_view TruncateQuery(std::u16string_view text);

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

  // Records end-of-session UMA metrics and clears their state so later view
  // teardown does not double-log.
  void RecordSessionMetrics();

 private:
  // The textfield, with the focus and key handling it needs inside the menu.
  class SearchField;

  raw_ptr<SearchField> search_field_ = nullptr;
};

#endif  // CHROME_BROWSER_UI_VIEWS_APP_MENU_APP_MENU_SEARCH_BAR_VIEW_H_
