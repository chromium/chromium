// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_APP_MENU_APP_MENU_SEARCH_CONTROLLER_H_
#define CHROME_BROWSER_UI_VIEWS_APP_MENU_APP_MENU_SEARCH_CONTROLLER_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/views/app_menu/app_menu_search_item.h"
#include "ui/base/class_property.h"
#include "ui/base/models/image_model.h"
#include "ui/gfx/range/range.h"

class AppMenuSearchBarView;
class FuzzyFinder;
struct FuzzySearchResult;

namespace actions {
class ActionItem;
class BaseAction;
}  // namespace actions

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(WrenchMenuSearchResultCategory)
enum class WrenchMenuSearchResultCategory {
  kAction = 0,
  kBookmark = 1,
  kTabGroup = 2,
  kRecentTab = 3,
  kSettingsFallback = 4,
  kMaxValue = kSettingsFallback,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ui/enums.xml)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(WrenchMenuSearchSessionOutcome)
enum class WrenchMenuSearchSessionOutcome {
  kClickedAction = 0,
  kClickedBookmark = 1,
  kClickedTabGroup = 2,
  kClickedRecentTab = 3,
  kClickedSettingsFallback = 4,
  kClearedAndSelectedMenuItem = 5,
  kDismissedWithResults = 6,
  kDismissedWithNoResults = 7,
  kFocusedNoQuery = 8,
  kQueryBelowMinLength = 9,
  kMaxValue = kQueryBelowMinLength,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ui/enums.xml)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(WrenchMenuSearchResultMatchSource)
enum class WrenchMenuSearchResultMatchSource {
  kExactTitle = 0,
  kFuzzyTitle = 1,
  kSecondaryText = 2,
  kSynonym = 3,
  kMultiToken = 4,
  kMaxValue = kMultiToken,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ui/enums.xml)

// Controller class responsible for managing the search lifecycle in the
// ChroMenu. Handles extracting searchable items from the app menu hierarchy,
// querying FuzzyFinder, and constructing an ephemeral ActionItem results tree
// for the UI to render. It searches whenever the search bar's query changes,
// owns the results tree, and has its `Delegate` show the results. When the
// query is cleared, it shows the main menu again.
class AppMenuSearchController {
 public:
  // Attached to clickable search result rows so ActionAppMenu can record the
  // selected result's category, 0-based display position across sections, and
  // match source.
  struct SearchResultMetadata {
    WrenchMenuSearchResultCategory category;
    int position = 0;
    WrenchMenuSearchResultMatchSource match_source =
        WrenchMenuSearchResultMatchSource::kExactTitle;
  };

  static const ui::ClassProperty<SearchResultMetadata*>* const
      kSearchResultMetadataKey;

  // Implemented by the app menu that shows the search results.
  class Delegate {
   public:
    virtual ~Delegate() = default;

    // Shows `results` in place of the rows below the search bar.
    virtual void ShowSearchResults(actions::ActionItem* results) = 0;

    // Restores the normal menu rows below the search bar.
    virtual void RestoreMenu() = 0;

    // Opens the settings page searching for `query`. Called when the "Search
    // in settings" row at the bottom of the search results is invoked.
    virtual void OpenSettingsSearch(std::u16string_view query) = 0;
  };

  // `search_bar` and `delegate` must outlive this controller.
  AppMenuSearchController(actions::ActionItem* menu_root,
                          AppMenuSearchBarView* search_bar,
                          Delegate* delegate);
  AppMenuSearchController(const AppMenuSearchController&) = delete;
  AppMenuSearchController& operator=(const AppMenuSearchController&) = delete;
  ~AppMenuSearchController();

  // Initializes the searchable index of items.
  // Must only be called once during the lifetime of this controller.
  void InitializeSearchIndex();

  // Runs query against the search index and returns a new ephemeral ActionItem
  // results tree for the caller to render. Returns null when query is below the
  // minimum length threshold.
  // InitializeSearchIndex() must be called before calling this.
  std::unique_ptr<actions::ActionItem> Search(std::u16string_view query);

  // Records settled query metrics and session outcome when the user activates a
  // search result.
  void OnSearchResultSelected(WrenchMenuSearchResultCategory category);

  // Records or suppresses session outcome metrics when a non-search menu item
  // is activated.
  void OnNormalMenuItemSelected();

  // Records the dismiss session outcome when the menu closes without a prior
  // selection. `search_focused_on_close` is true when the search field still
  // held focus as the menu began closing.
  void OnMenuClosed(bool search_focused_on_close);

  // Accessors for testing.
  bool is_search_index_initialized_for_testing() const {
    return fuzzy_finder_ != nullptr;
  }
  const std::vector<std::unique_ptr<AppMenuSearchItem>>&
  search_items_for_testing() const {
    return search_items_;
  }

 private:
  enum class QuerySettlement {
    kResultSelected,
    kNotSelected,
  };

  enum class SessionState {
    kNoTextInput,
    kQueryBelowMinLength,
    kSearchedNoResults,
    kSearchedWithResults,
    kFinalized,
  };

  // Snapshot of the active query's lengths and capped per-section counts,
  // emitted once when the query settles (selection, clear, or menu close) so
  // intermediate typing prefixes do not bias metrics. Stores counts only, never
  // query text.
  struct ActiveQueryMetrics {
    size_t query_char_count = 0;
    size_t query_word_count = 0;
    size_t action_count = 0;
    size_t bookmark_count = 0;
    size_t tab_group_count = 0;
    size_t recent_tab_count = 0;

    size_t total_results() const {
      return action_count + bookmark_count + tab_group_count + recent_tab_count;
    }
  };

  // Intermediate data structure holding categorized and capped search results
  // before they are transformed into an ephemeral ActionItem tree.
  // Each vector corresponds to a distinct section in the search results UI
  // and is capped to a maximum number of items (e.g. kMaxActions).
  struct SearchResults {
    struct Item {
      raw_ptr<actions::ActionItem> action_item = nullptr;

      // The title search matched (see ExtractItemTitle()), displayed as the
      // item's title in search results. It can differ from the action's own
      // text, e.g. a text override on the menu row or the action's tooltip.
      std::u16string_view title;

      // Secondary context text (e.g. parent submenu or folder name) displayed
      // as a breadcrumb beneath the item's title in search results.
      std::u16string_view breadcrumb;

      // The icon override of the indexed menu row, if any, displayed as the
      // item's icon in search results.
      std::optional<ui::ImageModel> icon_override;

      // Whether the indexed menu row is a checkbox item, so the search result
      // is rendered as one too, bound to the action's checked state.
      bool is_checkable = false;

      // Whether the indexed menu row supports middle-clicking, preserved on the
      // search result row.
      bool supports_middle_click = false;

      // Sorted, non-overlapping character spans in `title` to render in bold.
      std::vector<gfx::Range> highlight_ranges;

      // Strategy that matched this item, logged if the user selects it.
      WrenchMenuSearchResultMatchSource match_source =
          WrenchMenuSearchResultMatchSource::kExactTitle;
    };

    SearchResults();
    SearchResults(const SearchResults&) = delete;
    SearchResults& operator=(const SearchResults&) = delete;
    SearchResults(SearchResults&&);
    SearchResults& operator=(SearchResults&&);
    ~SearchResults();

    std::vector<Item> actions;
    std::vector<Item> recent_tabs;
    std::vector<Item> bookmarks;
    std::vector<Item> tab_groups;

    // Returns true if none of the sections contain any matched items.
    bool empty() const {
      return actions.empty() && recent_tabs.empty() && bookmarks.empty() &&
             tab_groups.empty();
    }
  };

  // Searches for the search bar's query and has `delegate_` show the results.
  // Restores the normal menu when the query is empty, and leaves the menu as it
  // is when the query is below the minimum query length threshold.
  void OnQueryChanged();

  // Show the main menu instead of the search results.
  void RestoreMenu();

  // Emits settled metrics for `active_query_metrics_` if present and clears it.
  void RecordSettledQueryMetrics(QuerySettlement settlement);

  // Records `outcome` once per menu session and finalizes `session_state_`.
  void RecordSessionOutcome(WrenchMenuSearchSessionOutcome outcome);

  // Recursively traverses action and its children to extract searchable leaf
  // items into search_items_, tracking contextual text and category types.
  void FlattenHierarchyRecursive(actions::BaseAction* action,
                                 AppMenuSearchItem::Type current_type,
                                 std::u16string_view context);

  // Creates and appends an AppMenuSearchItem to search_items_.
  void AddSearchItem(actions::BaseAction* action,
                     AppMenuSearchItem::Type type,
                     std::u16string_view title,
                     std::u16string_view secondary_text);

  // Processes a list of FuzzySearchResult by grouping matches into category
  // sections and capping each section to its maximum allowed count.
  SearchResults ProcessSearchResults(
      const std::vector<FuzzySearchResult>& matches) const;

  // Transforms categorized search results into an ephemeral ActionItem tree
  // organized by sections (Actions, Bookmarks, Recent Tabs, Tab Groups)
  // wrapping matched items in IndirectActionItems, and returns its root. The
  // tree always ends with a row that searches settings for 'query'.
  std::unique_ptr<actions::ActionItem> BuildSearchResultsTree(
      SearchResults results,
      std::u16string_view query) const;

  std::unique_ptr<actions::ActionItem> CreateSettingsSearchItem(
      std::u16string_view query) const;

  // The root ActionItem of the app menu.
  raw_ptr<actions::ActionItem> menu_root_;

  // The search bar whose query is searched.
  raw_ptr<AppMenuSearchBarView> search_bar_;

  // Shows the search results or the normal menu rows.
  raw_ptr<Delegate> delegate_;

  // Flattened list of searchable items extracted from the app menu hierarchy.
  std::vector<std::unique_ptr<AppMenuSearchItem>> search_items_;

  // Fuzzy search engine.
  std::unique_ptr<FuzzyFinder> fuzzy_finder_;

  // The search results shown below the search bar.
  std::unique_ptr<actions::ActionItem> search_results_;

  // Ensures the query-entered CUJ event is emitted at most once per menu open.
  bool has_emitted_query_entered_event_ = false;

  // Unsettled metrics for the currently displayed query, if any.
  std::optional<ActiveQueryMetrics> active_query_metrics_;

  SessionState session_state_ = SessionState::kNoTextInput;

  base::CallbackListSubscription query_changed_subscription_;
};

DECLARE_UI_CLASS_PROPERTY_TYPE(AppMenuSearchController::SearchResultMetadata*)

#endif  // CHROME_BROWSER_UI_VIEWS_APP_MENU_APP_MENU_SEARCH_CONTROLLER_H_
