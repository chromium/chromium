# Search Field Spec (Bling)

This document maps the specifications of the **Search Field** (Bling) component
across Figma and code.

______________________________________________________________________

## Overview

The **Search Field** lets users filter a data-dense collection of content—such
as History, Passwords, Bookmarks, Downloads, or the Tab Grid—by entering search
terms, modeled in the Bling Design Kit as a single `Search-field` component set
spanning resting, scrolled, focused, and typing states. On iOS, Chrome
implements in-surface search fields using UIKit's `UISearchController` and
`UISearchBar` attached to view controllers (or embedded standalone in the Tab
Grid toolbar), which is distinct from `OmniboxTextFieldIOS` used for the browser
address bar.

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                       | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                            |
| :----------------- | :---------------------------------------------------------------------------------------------------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Search-field`                                                                                                                                        | `UISearchController` / `UISearchBar` (UIKit)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                           |
| **Source Files**   | [Figma Link: `Search-field` (`2492:9814`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2492-9814&m=dev) | [ios/chrome/browser/history/ui_bundled/history_table_view_controller.mm](//src/ios/chrome/browser/history/ui_bundled/history_table_view_controller.mm)<br>[ios/chrome/browser/settings/ui_bundled/password/password_manager_view_controller.mm](//src/ios/chrome/browser/settings/ui_bundled/password/password_manager_view_controller.mm)<br>[ios/chrome/browser/bookmarks/ui_bundled/home/bookmarks_home_view_controller.mm](//src/ios/chrome/browser/bookmarks/ui_bundled/home/bookmarks_home_view_controller.mm)<br>[ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_top_toolbar.mm](//src/ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_top_toolbar.mm)<br>[ios/chrome/browser/shared/ui/table_view/table_view_navigation_controller_constants.h](//src/ios/chrome/browser/shared/ui/table_view/table_view_navigation_controller_constants.h)<br>[ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm](//src/ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm) |

> Source page:
> [`Search-field` (`2786:12104`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2786-12104)
> — showcase and guidance canvas containing `Core-components/Search-field`
> (`2786:12105`) and `Guidance/Search-field` (`3101:7987`). The main component
> set `Search-field` (`2492:9814`) lives in the Admin Core container
> `4095:15370`.
>
> Bling has no shared wrapper class for in-surface search fields; each feature
> instantiates UIKit's `UISearchController` (attached to
> `navigationItem.searchController`) or a standalone `UISearchBar` directly,
> sharing only window tinting from
> [appearance_customization.mm](//src/ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm)
> and two shared constants (`kTableViewNavigationAlphaForDisabledSearchBar`,
> `kTableViewNavigationScrimFadeDuration`) in
> [table_view_navigation_controller_constants.h](//src/ios/chrome/browser/shared/ui/table_view/table_view_navigation_controller_constants.h).
> Additional `UISearchController` consumers include
> [BookmarksFolderChooserViewController](//src/ios/chrome/browser/bookmarks/folder_chooser/ui/bookmarks_folder_chooser_view_controller.mm),
> [DownloadListTableViewController](//src/ios/chrome/browser/download/ui/download_list/download_list_table_view_controller.mm),
> [DriveFilePickerTableViewController](//src/ios/chrome/browser/drive_file_picker/ui/drive_file_picker_table_view_controller.mm),
> [SiteSettingsCategoryDetailViewController](//src/ios/chrome/browser/settings/site_settings/ui/site_settings_category_detail_view_controller.mm),
> [AddLanguageTableViewController](//src/ios/chrome/browser/settings/ui_bundled/language/add_language_table_view_controller.mm),
> [AutofillCountrySelectionTableViewController](//src/ios/chrome/browser/autofill/ui_bundled/address_editor/autofill_country_selection_table_view_controller.mm),
> [CountryCodePickerViewController](//src/ios/chrome/browser/phone_number/ui_bundled/country_code_picker_view_controller.mm),
> [PasswordViewController](//src/ios/chrome/browser/autofill/manual_fill/ui/password_view_controller.mm)
> (Manual Fill), and
> [CredentialListViewController](//src/ios/chrome/credential_provider_extension/ui/credential_list_view_controller.mm)
> (Credential Provider Extension).
>
> **Note on `OmniboxTextFieldIOS`**: Although legacy component trackers mapped
> `Search-field` to
> [OmniboxTextFieldIOS](//src/ios/chrome/browser/omnibox/ui/omnibox_text_field_ios.h),
> `OmniboxTextFieldIOS` is a specialized `UITextField` subclass for the browser
> address bar (with pre-edit selection, inline autocomplete, and additional URL
> text), which corresponds to the separate `Omnibox` page in the Bling Design
> Kit. In-surface search fields as specified in `Guidance/Search-field`
> ("Passwords or History") map to `UISearchController` / `UISearchBar`.

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes:

- `Search-field` (`2492:9814`): `State` (`Default` | `Scrolled` | `Focused` |
  `Typing`), plus component properties `searchText` (default `"Search"`),
  `showText` (boolean), and `showIcon` (boolean, toggles the trailing
  `microphone` icon on `State=Default` and `State=Scrolled`).

| Feature / Variant                        | Figma Component                                                                                      | Bling (iOS)                                                                                                                                                                                                                                                                                      |
| :--------------------------------------- | :--------------------------------------------------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Default (Resting / Unfocused)**        | `Search-field`: `State=Default` (`2492:9829`, `searchText`, `showText`, `showIcon`)                  | Inactive `UISearchController.searchBar` pinned in `UINavigationItem.searchController` with `hidesSearchBarWhenScrolling = NO` (History, Password Manager, Bookmarks, Downloads, Drive File Picker, Site Settings, Language, Country Pickers, Credential Provider Extension).                     |
| **Scrolled (Floating over Content)**     | `Search-field`: `State=Scrolled` (`22325:62462`, `searchText`, `showText`, `showIcon`)               | Navigation-bar `UISearchController.searchBar` while the underlying `UITableView` is scrolled under the navigation bar; UIKit automatically transitions the search bar chrome (Liquid Glass on iOS 26; blurred navigation bar pre-iOS 26) because `hidesSearchBarWhenScrolling = NO`.             |
| **Focused (Empty, Active Search)**       | `Search-field`: `State=Focused` (`2492:9822`, `searchText`, `showText`)                              | Active `UISearchController` (`isActive = YES`) or focused `TabGridTopToolbar._searchBar` (`becomeFirstResponder`) with empty `searchBar.text`, showing placeholder text, insertion caret, cancel/dismiss button, and a custom tap-to-dismiss scrim overlay.                                      |
| **Typing (Query Entered)**               | `Search-field`: `State=Typing` (`2492:9815`, `searchText`, `showText`)                               | Active `UISearchController` or `TabGridTopToolbar._searchBar` with non-empty `searchBar.text`, live filtering via `UISearchResultsUpdating` (`updateSearchResultsForSearchController:`) or `UISearchBarDelegate` (`searchBar:textDidChange:`), scrim hidden, native clear button visible.        |
| **Trailing Dictation / Microphone Icon** | `showIcon` (`microphone` SF Symbol on `State=Default` & `State=Scrolled`)                            | Not explicitly enabled on Bling `UISearchBar` surfaces (no `showsBookmarkButton` or custom `rightView` dictation trigger); users rely on iOS keyboard dictation.                                                                                                                                 |
| **Trailing Clear Button**                | `multiply.circle.fill` (embedded in `State=Focused` & `State=Typing`)                                | UIKit's built-in `UISearchTextField` clear button, shown automatically only while editing non-empty text.                                                                                                                                                                                        |
| **External Cancel / Dismiss Control**    | Trailing `40×40px` Liquid Glass `FAB` (`2578:4989`, `2578:4981`) in `State=Focused` & `State=Typing` | Managed automatically by `UISearchController` (circular Liquid Glass `xmark` button on iOS 26; text `"Cancel"` button pre-iOS 26). In `TabGridTopToolbar`, paired manually with `_cancelSearchButton` (`DefaultCloseButtonForToolbar()` on iOS 26; `IDS_IOS_TAB_GRID_CANCEL_BUTTON` pre-iOS 26). |
| **Disabled / Edit-Mode State**           | *(Not modeled)*                                                                                      | `searchBar.userInteractionEnabled = NO` and `searchBar.alpha = kTableViewNavigationAlphaForDisabledSearchBar` (`0.5f`) while bulk editing in History, Password Manager, Bookmarks, and Site Settings.                                                                                            |
| **Empty-Focus Scrim Overlay**            | *(Not modeled)*                                                                                      | `obscuresBackgroundDuringPresentation = NO` paired with a feature-local `UIControl` scrim (`kScrimBackgroundColor`, `#000000` at `40%` alpha) shown when active with empty text and dismissed on tap (`searchController.active = NO`).                                                           |
| **Empty-Collection Detachment**          | *(Not modeled)*                                                                                      | `self.navigationItem.searchController = nil` when the underlying collection has no entries (History and Password Manager; History adds a `0.3s` `dispatch_after` on iOS 26 when exiting search to work around `crbug.com/430383178`).                                                            |
| **Standalone Toolbar Search Bar**        | *(Not modeled)*                                                                                      | `TabGridTopToolbar` embeds a standalone `UISearchBar` (no `UISearchController`), toggled via `TabGridMode::kSearch` from a leading magnifying-glass toolbar button (`_searchButton`), with a dedicated `_cancelSearchButton`.                                                                    |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

| Design Attribute                            | Figma Design Token                                                                                                                                                                                                                                                                                                                                               | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     |
| :------------------------------------------ | :--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Resting Container Fill (`Default`)**      | `bling/sys/background/default/quaternary`<br>(`#DDE0E1`)                                                                                                                                                                                                                                                                                                         | UIKit `UISearchBar` system text field background (`UISearchTextField` default capsule fill). Outer `searchBar.backgroundColor` is set to `UIColor.clearColor` in History, Password Manager, Bookmarks, Bookmarks Folder Chooser, and Manual Fill; `CredentialListViewController` sets `barTintColor = BackgroundColor()`. *(Semantic `kTextfieldBackgroundColor` `#E8EAED` / `#5F6367` in [semantic_color_names.h](//src/ios/chrome/common/ui/colors/semantic_color_names.h) is omnibox-only.)* |
| **Scrolled Container Material & Shadow**    | `bling/sys/materials/liquid-glass/light/clear-s` (`#333333`, `#FFFFFF`, `#F7F7F7`) + `Elevation/Elevation +13` (`0px 4px 12px 0px`, `bling/elevation/+13/Key/Color` `#1F1F1F1F`)                                                                                                                                                                                 | UIKit `UINavigationBar` + `UISearchController` automatic scroll-edge material (Liquid Glass on iOS 26; translucent navigation bar tinted `kGroupedPrimaryBackgroundColor` `#F1F3F4` light / `#202124` dark in [table_view_navigation_controller.mm](//src/ios/chrome/browser/shared/ui/table_view/table_view_navigation_controller.mm) pre-iOS 26).                                                                                                                                             |
| **Focused & Typing Container Material**     | `Liquid-glass-m`: `bling/sys/materials/liquid-glass/light/regular` (`#262626`, `#F5F5F5`), `Glass/Regular/Light` (radius `20px`) + `Elevation/Elevation +13` (`0px 4px 12px 0px #1F1F1F1F`)                                                                                                                                                                      | UIKit `UISearchController` active field styling (Liquid Glass on iOS 26; system filled search text field pre-iOS 26). Exception: [country_code_picker_view_controller.mm](//src/ios/chrome/browser/phone_number/ui_bundled/country_code_picker_view_controller.mm) sets `_searchController.searchBar.backgroundColor` to `kSecondaryBackgroundColor` (`#F1F3F4` / `#353739`) while scrim is active.                                                                                             |
| **Placeholder Text Color**                  | `Default`: `bling/sys/text/level-8` (`#7C7E82`)<br>`Scrolled`: `bling/sys/action/level-6` (`#80868B`)<br>`Focused`: `bling/sys/vibrant/secondary` (`#999999`)                                                                                                                                                                                                    | UIKit default `UISearchBar` placeholder tint (`UIColor.secondaryLabelColor` / system placeholder color). *(Semantic `kTextfieldPlaceholderColor` `#80868A` / `#BDC1C5` is not applied to `UISearchBar`.)*                                                                                                                                                                                                                                                                                       |
| **Entered Text Color**                      | `Typing`: `bling/sys/vibrant/primary` (`#333333`)                                                                                                                                                                                                                                                                                                                | UIKit default `UISearchTextField` text color (`UIColor.labelColor`).                                                                                                                                                                                                                                                                                                                                                                                                                            |
| **Cursor / Insertion Caret & Control Tint** | `bling/sys/background/color/blue/600` (`#1A73E8`), `2×23px`, corner radius `bling/shape/corner-radius/2` (`2px`)                                                                                                                                                                                                                                                 | UIKit system insertion caret and text selection inheriting `UIWindow.tintColor` → `kBlueColor` (`#1A73E8` light / `#8AB4F8` dark, set in [appearance_customization.mm](//src/ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm)).                                                                                                                                                                                                                                            |
| **Leading Search Icon**                     | SF Symbol magnifying glass (`search` `2578:6054`), `24×24px` frame, `Symbols/Small (Regular)` (`SF Pro` Regular `400`, `19px`/`22px`, `0px` tracking), `bling/sys/vibrant/primary` (`#333333`)                                                                                                                                                                   | UIKit built-in `UISearchBar` magnifying glass icon (`searchTextField.leftView`, system secondary tint). In `TabGridTopToolbar`, the separate entrypoint button uses `SymbolSearch` at `22pt` (`kSymbolSearchImagePointSize`).                                                                                                                                                                                                                                                                   |
| **Trailing Microphone Icon**                | `Default` & `Scrolled`: SF Symbol `microphone` (`2338:12553`), `24×24px` frame, `Symbols/Small (Regular)` (`19px`/`22px`), `bling/sys/text/level-8` (`#7C7E82`, `Default`) / `bling/sys/vibrant/secondary` (`#999999`, `Scrolled`)                                                                                                                               | Not rendered by Bling `UISearchBar` configurations (UIKit defaults `showsBookmarkButton = NO` and adds no custom microphone icon).                                                                                                                                                                                                                                                                                                                                                              |
| **Trailing Clear Button**                   | `Focused` & `Typing`: SF Symbol `multiply.circle.fill`, `24×24px` frame, `Symbols/Small (Medium)` (`SF Pro` Medium `510`, `19px`/`22px`), `bling/sys/vibrant/secondary` (`#999999`)                                                                                                                                                                              | UIKit native `UISearchTextField` clear button (`xmark.circle.fill`, system secondary tint), visible only when `text.length > 0`.                                                                                                                                                                                                                                                                                                                                                                |
| **External Cancel / Dismiss Button**        | `Focused` & `Typing`: `40×40px` `FAB` (`Liquid-glass-s`: `bling/sys/materials/liquid-glass/light/clear-s` + `bling/sys/materials/liquid-glass/light/shadow-s` + `Elevation/Elevation +13`, radius `999px`), `24×24px` icon in `Symbols/Small (Medium)` (`19px`/`22px`), `bling/sys/vibrant-controls/quaternary` (`#1C1C1E`) — currently renders SF Symbol `plus` | UIKit `UISearchController` native cancel control (circular Liquid Glass `xmark` on iOS 26; `kBlueColor`-tinted `"Cancel"` text pre-iOS 26). `TabGridTopToolbar` renders `_cancelSearchButton` (`minWidth = 44pt`) with `DefaultCloseButtonForToolbar()` (`SymbolXMark`, `22pt` Regular) on iOS 26 and localized `"Cancel"` text pre-iOS 26.                                                                                                                                                     |
| **Typography (Placeholder & Input)**        | `Body/Large (Medium)` — `bling/font/font-family/default` (`SF Pro`), `bling/font/font-weight/medium` (`510`), `bling/font/font-size/body/body-large` (`17px`), `bling/font/line-height/body/body-large` (`22px`), `bling/font/letter-spacing/body/body-large-tight` (`-0.41px`)                                                                                  | UIKit `UISearchTextField` default `UIFontTextStyleBody` (`SF Pro` Regular `400`, `17pt` at default Dynamic Type, scaling automatically with user content size category).                                                                                                                                                                                                                                                                                                                        |
| **Height & Width**                          | `343×40px` total across all 4 states; inner field narrows to `291×40px` in `Focused`/`Typing` beside the `40×40px` `FAB`                                                                                                                                                                                                                                         | UIKit `UISearchBar` intrinsic height (system capsule height on iOS 26; `36pt` text field inside `56pt` bar pre-iOS 26), spanning full navigation bar width. `TabGridTopToolbar` caps `_searchBar` to `50%` of `safeAreaLayoutGuide` width (`kTabGridSearchBarNonCompactWidthRatioModifier = 0.5f`) in regular width.                                                                                                                                                                            |
| **Padding & Gaps**                          | `Default` & `Scrolled`: `bling/shape/spacing/8` (`8px`) all-around padding<br>`Focused` & `Typing`: `8px` horizontal padding, `bling/shape/spacing/12` (`12px`) gap between field and `FAB`<br>Search icon wrapper: `bling/shape/spacing/2` (`2px`) trailing padding                                                                                             | UIKit `UISearchBar` system internal insets. `TabGridTopToolbar` applies `HorizontalMargin()` = `8pt` on iOS 26 (`kHorizontalMarginiOS26`) / `4pt` pre-iOS 26 (`kHorizontalMarginPre26`) between `_searchBar`, `_cancelSearchButton`, and container edges.                                                                                                                                                                                                                                       |
| **Corner Radius**                           | Outer field & `FAB`: `bling/shape/corner-radius/fully-rounded` (`999px`)<br>Inner `Clear` Liquid Glass layer (`Scrolled`, `Focused`, `Typing`): `bling/shape/corner-radius/34` (`34px`)                                                                                                                                                                          | UIKit system capsule/pill radius on iOS 26 (`UISearchBar` rounded-rectangle `~10pt` pre-iOS 26).                                                                                                                                                                                                                                                                                                                                                                                                |
| **Disabled Opacity & Scrim Overlay**        | *(Not modeled)*                                                                                                                                                                                                                                                                                                                                                  | Disabled alpha: `kTableViewNavigationAlphaForDisabledSearchBar` (`0.5f`).<br>Scrim fill: `kScrimBackgroundColor` (`#000000` at `40%` alpha), animated over `kTableViewNavigationScrimFadeDuration` (`0.2s`).                                                                                                                                                                                                                                                                                    |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. In-surface `UISearchController` / `UISearchBar` vs. `OmniboxTextFieldIOS`

- **Figma**: Positions `Search-field` (`2492:9814`) strictly for in-surface
  filtering of data-dense collections (`Guidance/Search-field` `3101:7987`
  explicitly cites Passwords and History and illustrates Chrome's History view),
  separate from the Bling Design Kit's `Omnibox` page.
- **Bling (iOS)**: In-surface search uses UIKit's `UISearchController` /
  `UISearchBar` across 12+ view controllers, whereas
  [OmniboxTextFieldIOS](//src/ios/chrome/browser/omnibox/ui/omnibox_text_field_ios.h)
  is a custom `UITextField` subclass dedicated to browser URL/web-search entry
  with pre-edit selection and inline autocomplete. Downstream docs and trackers
  should map `Search-field` to `UISearchController` / `UISearchBar`, not
  `OmniboxTextFieldIOS`.

### 2. No shared Bling search wrapper (duplicated boilerplate across surfaces)

- **Figma**: Provides a single reusable `Search-field` component set.
- **Bling (iOS)**: There is no shared `ChromeSearchController` or table-view
  search helper. Every consumer (`HistoryTableViewController`,
  `PasswordManagerViewController`, `BookmarksHomeViewController`,
  `BookmarksFolderChooserViewController`,
  `SiteSettingsCategoryDetailViewController`, `AddLanguageTableViewController`,
  `AutofillCountrySelectionTableViewController`,
  `CountryCodePickerViewController`, `DriveFilePickerTableViewController`,
  `DownloadListTableViewController`) manually duplicates `UISearchController`
  initialization, `obscuresBackgroundDuringPresentation = NO`,
  `definesPresentationContext = YES`, `hidesSearchBarWhenScrolling = NO`, custom
  `UIControl` scrim management, and OS-specific workarounds—such as
  `searchBarPlacementAllowsToolbarIntegration = NO` on iOS 26 in Bookmarks,
  `0.3s` `dispatch_after` detachment in History (`crbug.com/430383178`), and
  divergent iOS 26 scrim constraint anchoring.

### 3. UIKit-delegated styling vs. Figma tokens and unused `kTextfield*` colors

- **Figma**: Specifies custom Bling surface, text, and Liquid Glass tokens
  (`bling/sys/background/default/quaternary`, `bling/sys/text/level-8`,
  `bling/sys/action/level-6`, `bling/sys/vibrant/secondary`,
  `bling/sys/vibrant/primary`) and `Body/Large (Medium)` (`510` weight)
  typography.
- **Bling (iOS)**: Almost all `UISearchBar` surfaces leave container fills,
  corner radii, icon tints, and typography (`UIFontTextStyleBody`, Regular
  `400`) entirely to UIKit defaults—setting only
  `searchBar.backgroundColor = UIColor.clearColor` and inheriting `kBlueColor`
  from `UIWindow.tintColor`. The shared `kTextfieldBackgroundColor` and
  `kTextfieldPlaceholderColor` semantic colors in
  [semantic_color_names.h](//src/ios/chrome/common/ui/colors/semantic_color_names.h)
  are consumed by the omnibox/fakebox rather than `UISearchBar`, and
  `CountryCodePickerViewController` / `CredentialListViewController` introduce
  inconsistent one-off `backgroundColor` and `barTintColor` overrides.

### 4. Navigation-bar `UISearchController` vs. standalone toolbar `UISearchBar` in Tab Grid

- **Figma**: Models only a standalone pill search field and does not distinguish
  between navigation-bar search (`UISearchController`) and toolbar-hosted search
  modes.
- **Bling (iOS)**: While list-based surfaces embed `UISearchController` in
  `UINavigationItem.searchController`,
  [TabGridTopToolbar](//src/ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_top_toolbar.mm)
  embeds a standalone `UISearchBar` paired with a separate
  `_cancelSearchButton`, toggled via `TabGridMode::kSearch` and constrained to
  `50%` width on regular-width displays
  (`kTabGridSearchBarNonCompactWidthRatioModifier`).

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. Incorrect `plus` icon on the Focused and Typing dismiss `FAB` in Figma

In both `State=Focused` (`2492:9822`) and `State=Typing` (`2492:9815`), the
trailing `40×40px` Liquid Glass `FAB` (`2578:4989`, `2578:4981`) renders SF
Symbol `plus` (`+`) instead of `xmark` (`×`). On iOS 26, UIKit's
`UISearchController` (and Bling's `TabGridTopToolbar._cancelSearchButton` via
`DefaultCloseButtonForToolbar()`) displays an `xmark` close/cancel icon to
dismiss active search (and localized `"Cancel"` text prior to iOS 26).

### 2. Clear button (`multiply.circle.fill`) visible in empty `State=Focused`

Figma displays the `multiply.circle.fill` clear button inside `State=Focused`
(`2492:9822`) while the field still holds only placeholder text (`"Search"`). In
UIKit's `UISearchBar`, the clear button appears only once at least one character
has been typed (`State=Typing`).

### 3. Trailing dictation microphone shown in Figma but absent in Bling

Figma enables the trailing `microphone` icon (`showIcon = true`) by default in
`State=Default` and `State=Scrolled`. None of Bling's in-surface
`UISearchController` or `UISearchBar` implementations configure an in-field
microphone button; voice dictation is accessed from the iOS software keyboard.

### 4. Unmodeled code states and `State=Scrolled` omitted from showcase

- **Missing from Figma main**: Bling's edit-mode disabled state
  (`userInteractionEnabled = NO`, `alpha = 0.5f`), empty-focus tap-to-dismiss
  scrim (`kScrimBackgroundColor`), and empty-collection search bar hiding are
  not modeled in `Search-field` (`2492:9814`).
- **Missing from showcase**: `Core-components/Search-field` (`2786:12105`) only
  displays `PLACEHOLDER` (`State=Default`), `FOCUSED` (`State=Focused`), and
  `TYPING` (`State=Typing`), omitting `State=Scrolled` (`22325:62462`).

### 5. Legacy iOS 18 guidance imagery and internal token inconsistencies

- `Guidance/Search-field` (`3101:7987`) is tagged `INHERITED FROM iOS18` and
  shows pre-iOS 26 rounded-rectangle search bar screenshots (including a 2020
  History screen mockup), while the core component (`2492:9814`) has been
  updated to iOS 26 pill-shaped Liquid Glass.
- Across states, Figma uses three distinct placeholder text color tokens
  (`bling/sys/text/level-8` `#7C7E82` in `Default`, `bling/sys/action/level-6`
  `#80868B` in `Scrolled`, and `bling/sys/vibrant/secondary` `#999999` in
  `Focused`) and nests a `34px`-radius `Clear` glass layer inside a `999px`
  fully-rounded parent container.

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- Use search fields only in data-dense experiences—such as Passwords, History,
  Bookmarks, Downloads, or long selection lists—where filtering improves content
  discovery, efficiency, and flexibility.
- Keep in-surface search fields focused on filtering the current collection; do
  not use them as a substitute for the browser address bar or general web
  navigation.
- Keep the search field persistently visible in the navigation area of
  searchable lists rather than collapsing it on scroll, and hide the search
  field altogether when the underlying collection is empty.
- Display clear, concise placeholder text (such as "Search" or a scoped label
  like "Search Tabs") so users understand what collection they are filtering.
- Reveal a clear button only while the field contains entered text so users can
  reset the query with one tap, and always provide an explicit cancel or close
  control beside an active search field to exit search mode.
- Dim inactive list content behind a tap-to-dismiss scrim when the search field
  is focused with an empty query, then remove the scrim immediately as matching
  results appear; disable search interaction while bulk selection or edit mode
  is active.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **Navigation-bar integration & iOS 26 behavior**: Prefer UIKit's
  `UISearchController` attached to `navigationItem.searchController` with
  `hidesSearchBarWhenScrolling = NO`,
  `obscuresBackgroundDuringPresentation = NO`, and
  `definesPresentationContext = YES`. Set
  `navigationItem.searchBarPlacementAllowsToolbarIntegration = NO` on iOS 26+
  when the screen owns a dedicated bottom toolbar (as in
  `BookmarksHomeViewController`), and explicitly set
  `preferredSearchBarPlacement = UINavigationItemSearchBarPlacementStacked` when
  stacked header placement is required (`DriveFilePickerTableViewController`,
  `CountryCodePickerViewController`).
- **Lifecycle & dismissal safety**: Dismiss active `UISearchController`
  instances in `viewDidDisappear:` (`PasswordManagerViewController`) and call
  `[searchBar endEditing:YES]` in `presentationControllerWillDismiss:`
  (`HistoryTableViewController`) so the keyboard does not linger and UIKit does
  not retain or crash on dismissed search controllers.
- **VoiceOver & focus routing**: Set explicit `accessibilityIdentifier` values
  on `searchBar` (and `searchBar.searchTextField` when dynamic identifiers are
  needed, as in `TabGridViewController`). While the empty-focus scrim is
  displayed, set `tableView.accessibilityElementsHidden = YES` and
  `tableView.scrollEnabled = NO` so VoiceOver does not traverse obscured list
  rows behind the scrim. When programmatically activating a standalone
  `UISearchBar` (such as `TabGridTopToolbar`), defer `becomeFirstResponder` to
  the next runloop turn so VoiceOver transitions smoothly and announces the
  opened search field.
- **Touch targets & Dynamic Type**: Rely on UIKit's native `UISearchBar` /
  `UISearchTextField` sizing and `UIFontTextStyleBody` Dynamic Type scaling
  rather than fixed frame heights. Custom external cancel buttons (like
  `TabGridTopToolbar._cancelSearchButton`) must enforce at least Apple HIG's
  `44×44pt` minimum touch target (`kButtonMinWidth = 44`).
- **Keyboard handling & RTL**: Implement `searchBarSearchButtonClicked:` to
  resign first responder on standalone search bars, register
  `UIKeyCommand.cr_close` on modal host view controllers for Escape dismissal,
  and rely on UIKit's automatic RTL mirroring for `UISearchBar` (using
  `leadingAnchor`/`trailingAnchor` for custom toolbar layouts).

### 3. Icon Usage Guidelines

- **Leading search icon**: Use UIKit's built-in `UISearchBar` magnifying glass
  icon inside the field. When a toolbar button triggers a dedicated search mode
  (as in `TabGridTopToolbar`), use SF Symbol `magnifyingglass` (`SymbolSearch`
  at `22pt`).
- **Clear button**: Rely on UIKit's native `UISearchTextField` clear button
  (`xmark.circle.fill`), which automatically appears only when the query is
  non-empty.
- **Cancel / dismiss button**: Let `UISearchController` render the platform
  cancel action (circular Liquid Glass `xmark` on iOS 26, localized `"Cancel"`
  text pre-iOS 26). For standalone `UISearchBar` toolbars, use
  `DefaultCloseButtonForToolbar()` (`SymbolXMark`, `22pt` Regular) on iOS 26+
  and localized `"Cancel"` text on earlier iOS versions—never use a `plus` (`+`)
  icon for search dismissal.
- **Dictation microphone**: Do not add a custom in-field microphone icon for
  standard list filtering; rely on the system keyboard dictation button unless
  the feature requires a custom voice-search pipeline.
