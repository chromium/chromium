// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PAGE_LOAD_METRICS_CHROME_NAVIGATION_INITIATOR_H_
#define CHROME_BROWSER_PAGE_LOAD_METRICS_CHROME_NAVIGATION_INITIATOR_H_

#include <optional>

#include "components/page_load_metrics/browser/navigation_initiator.h"

// `page_load_metrics::NavigationInitiator`s that are specific to //chrome.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused. Both the value and the name must be
// unique across all the layers; use 200-255 for new ones.
//
// Note that an initiator that `ui::PageTransition` can tell (e.g. a link click
// or a reload) must not be defined here. See
// `page_load_metrics::NavigationInitiator` for more details.
//
// LINT.IfChange(ChromeNavigationInitiator)
namespace chrome_navigation_initiator {

// Numeric IDs backing the `NavigationInitiator` definitions below and the
// generated Java `@ChromeNavigationInitiator` `@IntDef`. Define every new
// initiator's ID here and pass `static_cast<int>(Id::k...)` when defining its
// `NavigationInitiator` constant.
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.chrome.browser.page_load_metrics
// GENERATED_JAVA_CLASS_NAME_OVERRIDE: ChromeNavigationInitiator
// GENERATED_JAVA_PREFIX_TO_STRIP: k
enum class Id : int {
  // Navigation triggered from the bookmark bar.
  //
  // Attached when opening bookmarks by clicking a top-level bookmark button on
  // the bookmark bar, or via the bookmark bar page handler. Note that bookmarks
  // inside folders are not supported yet.
  kBookmarkBar = 1,

  // Navigation triggered from the New Tab Page (NTP).
  //
  // Attached when clicking a Most Visited tile or shortcut on the NTP.
  kNewTabPage = 2,

  // Navigation triggered from the omnibox by typing a URL directly.
  //
  // Attached by `ChromeOmniboxClient` (Desktop) or
  // `AutocompleteControllerAndroid` (Android) when the user enters a URL
  // directly (`ui::PAGE_TRANSITION_TYPED`).
  kOmniboxDirectUrlInput = 3,

  // Navigation triggered from the omnibox by submitting a search query.
  //
  // Attached by `ChromeOmniboxClient` (Desktop) or
  // `AutocompleteControllerAndroid` (Android) when the user searches with the
  // default search engine (`ui::PAGE_TRANSITION_GENERATED`).
  kOmniboxDefaultSearchEngine = 4,

  // Navigation triggered by searching from the context menu.
  //
  // - Android: "Web search" from the text selection context menu.
  // - Desktop: "Search [default search engine] for ..." from the right-click
  //   menu on selected text.
  kContextMenuSearch = 9,

  // Navigation triggered by opening a link from the context menu.
  //
  // - Android: "Open in new tab", "Open in Incognito tab", etc. from the long
  //   press context menu on a link.
  // - Desktop: "Open link in new tab", "Open link in new window", "Open link in
  //   Incognito window", etc. from the right-click menu on a link.
  kContextMenuOpenLink = 10,

  // Navigation triggered from the New Tab Page (NTP) Realbox.
  //
  // Attached by `RealboxOmniboxClient` for both search and URL navigations
  // initiated from the NTP Realbox (via `OnAutocompleteAccept()` or
  // `OpenUrl()`).
  kNewTabPageRealbox = 200,

  // Navigation triggered from an external-app Android Chrome Custom Tab (CCT).
  //
  // Attached upfront on `LoadUrlParams` via `ChromeNavigationUiData` for
  // non-Chrome-opened (`!isOpenedByChrome()`) `ActivityType.CUSTOM_TAB` and
  // `ActivityType.AUTH_TAB` launches, as well as non-TWA, non-Chrome-opened
  // early-navigation loads.
  //
  // Note that `mayLaunchUrl()` speculative hidden-tab loads commit their
  // primary main frame before a launch `Intent` exists, so unshown hidden-tab
  // speculations and TWA launches that consume a matching hidden tab also
  // record `kChromeCustomTabs`.
  kChromeCustomTabs = 203,

  // Navigation triggered from the omnibox in AI Mode (or non-conventional
  // tool modes routed through AI Mode URL adjustment or the AI Mode chip).
  //
  // - Android: Omnibox AI Mode text queries, attachment-only queries, and
  //   AI Mode activation-chip direct loads.
  // - Desktop: Omnibox AI Mode Popup and Omnibox Everywhere AI Mode
  //   navigations.
  kOmniboxAiMode = 204,

  // Navigation triggered from an AI Mode entry point on the New Tab Page (NTP).
  //
  // - Android: NTP Composeplate AI Mode button (direct SRP load) and Desktop
  //   Android NTP search-box AI chip.
  // - Desktop: NTP Action Chips and NTP Composebox.
  kNewTabPageAiMode = 205,
};

inline constexpr page_load_metrics::NavigationInitiator kBookmarkBar{
    static_cast<int>(Id::kBookmarkBar), "BookmarkBar"};
inline constexpr page_load_metrics::NavigationInitiator kNewTabPage{
    static_cast<int>(Id::kNewTabPage), "NewTabPage"};
inline constexpr page_load_metrics::NavigationInitiator kOmniboxDirectUrlInput{
    static_cast<int>(Id::kOmniboxDirectUrlInput), "OmniboxDirectUrlInput"};
inline constexpr page_load_metrics::NavigationInitiator
    kOmniboxDefaultSearchEngine{
        static_cast<int>(Id::kOmniboxDefaultSearchEngine),
        "OmniboxDefaultSearchEngine"};
inline constexpr page_load_metrics::NavigationInitiator kContextMenuSearch{
    static_cast<int>(Id::kContextMenuSearch), "ContextMenuSearch"};
inline constexpr page_load_metrics::NavigationInitiator kContextMenuOpenLink{
    static_cast<int>(Id::kContextMenuOpenLink), "ContextMenuOpenLink"};
inline constexpr page_load_metrics::NavigationInitiator kNewTabPageRealbox{
    static_cast<int>(Id::kNewTabPageRealbox), "NewTabPageRealbox"};
inline constexpr page_load_metrics::NavigationInitiator kChromeCustomTabs{
    static_cast<int>(Id::kChromeCustomTabs), "ChromeCustomTabs"};
inline constexpr page_load_metrics::NavigationInitiator kOmniboxAiMode{
    static_cast<int>(Id::kOmniboxAiMode), "OmniboxAiMode"};
inline constexpr page_load_metrics::NavigationInitiator kNewTabPageAiMode{
    static_cast<int>(Id::kNewTabPageAiMode), "NewTabPageAiMode"};
// LINT.ThenChange(
//     //tools/metrics/histograms/metadata/navigation/enums.xml:NavigationInitiatorType,
//     //tools/metrics/histograms/metadata/preloading/histograms.xml:NavigationInitiator
// )

// Resolves a numeric initiator `id` to its `//chrome` `NavigationInitiator`,
// or returns `std::nullopt` if `id` does not match a known `//chrome`
// initiator.
inline constexpr std::optional<page_load_metrics::NavigationInitiator> FromId(
    int id) {
  switch (static_cast<Id>(id)) {
    case Id::kBookmarkBar:
      return kBookmarkBar;
    case Id::kNewTabPage:
      return kNewTabPage;
    case Id::kOmniboxDirectUrlInput:
      return kOmniboxDirectUrlInput;
    case Id::kOmniboxDefaultSearchEngine:
      return kOmniboxDefaultSearchEngine;
    case Id::kContextMenuSearch:
      return kContextMenuSearch;
    case Id::kContextMenuOpenLink:
      return kContextMenuOpenLink;
    case Id::kNewTabPageRealbox:
      return kNewTabPageRealbox;
    case Id::kChromeCustomTabs:
      return kChromeCustomTabs;
    case Id::kOmniboxAiMode:
      return kOmniboxAiMode;
    case Id::kNewTabPageAiMode:
      return kNewTabPageAiMode;
  }
  return std::nullopt;
}

}  // namespace chrome_navigation_initiator

// Records that `navigation_handle` was served by DSEv1 search prefetch, which
// is out of the `content::PreloadServingMetrics` pipeline.
//
// TODO(https://crbug.com/517725655): Remove this once DSEv1 search prefetch is
// migrated to `content::PrefetchService`.
void MarkNavigationServedBySearchPrefetch(
    content::NavigationHandle& navigation_handle);

#endif  // CHROME_BROWSER_PAGE_LOAD_METRICS_CHROME_NAVIGATION_INITIATOR_H_
