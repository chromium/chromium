# Toolbar Spec (Bling)

This document maps the specifications of the **Toolbar** (Chrome browser Toolbar
and Tab Switcher Toolbar in Bling Figma) component across Figma and code.

______________________________________________________________________

## Overview

The **Toolbar** provides persistent access to Chrome's primary browser
navigation controls, omnibox address bar, tab switcher entry point, and overflow
menu across top, bottom, fullscreen, and iPad layouts, as well as action bars in
the Tab Switcher. On iOS (Bling), the browser toolbar is implemented by a
unified `ToolbarViewController` (default on HEAD under Next IA, with an opt-in
iOS 26 Liquid Glass mode) alongside the legacy split `PrimaryToolbarView` /
`SecondaryToolbarView` stack, while the Tab Switcher bottom toolbar and in-bar
badges are implemented separately by `TabGridBottomToolbar` and
`LocationBarBadgeViewController`.

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                |
| :----------------- | :--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Toolbar`<br>`.base.toolbar-buttons`<br>`.base.toolbar-icon-button`<br>`.base.toolbar-action-list`<br>`.base.toolbar-action-item`<br>`.base.toolbar-badge`                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                   | `ToolbarViewController`<br>`ToolbarView`<br>`ToolbarButton`<br>`ToolbarTabGridBadgeButton`<br>`AdaptiveToolbarViewController`<br>`PrimaryToolbarView`<br>`SecondaryToolbarView`<br>`LegacyToolbarButton`<br>`TabGridBottomToolbar`<br>`TabGridNewTabButton`<br>`LocationBarBadgeViewController`                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                            |
| **Source Files**   | [Figma Link: `Toolbar` (`2851:8147`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2851-8147&m=dev)<br>[Figma Link: `.base.toolbar-buttons` (`20981:138923`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=20981-138923&m=dev)<br>[Figma Link: `.base.toolbar-icon-button` (`20981:139808`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=20981-139808&m=dev)<br>[Figma Link: `.base.toolbar-action-list` (`21032:54913`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=21032-54913&m=dev)<br>[Figma Link: `.base.toolbar-action-item` (`21032:51602`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=21032-51602&m=dev)<br>[Figma Link: `.base.toolbar-badge` (`22501:62985`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=22501-62985&m=dev) | [ios/chrome/browser/toolbar/ui/toolbar_view_controller.h](//src/ios/chrome/browser/toolbar/ui/toolbar_view_controller.h)<br>[ios/chrome/browser/toolbar/ui/toolbar_view.h](//src/ios/chrome/browser/toolbar/ui/toolbar_view.h)<br>[ios/chrome/browser/toolbar/ui/buttons/toolbar_button.h](//src/ios/chrome/browser/toolbar/ui/buttons/toolbar_button.h)<br>[ios/chrome/browser/toolbar/ui/buttons/toolbar_tab_grid_badge_button.h](//src/ios/chrome/browser/toolbar/ui/buttons/toolbar_tab_grid_badge_button.h)<br>[ios/chrome/browser/toolbar/legacy/ui_bundled/adaptive_toolbar_view_controller.h](//src/ios/chrome/browser/toolbar/legacy/ui_bundled/adaptive_toolbar_view_controller.h)<br>[ios/chrome/browser/toolbar/legacy/ui_bundled/primary_toolbar_view.h](//src/ios/chrome/browser/toolbar/legacy/ui_bundled/primary_toolbar_view.h)<br>[ios/chrome/browser/toolbar/legacy/ui_bundled/secondary_toolbar_view.h](//src/ios/chrome/browser/toolbar/legacy/ui_bundled/secondary_toolbar_view.h)<br>[ios/chrome/browser/toolbar/legacy/ui_bundled/buttons/legacy_toolbar_button.h](//src/ios/chrome/browser/toolbar/legacy/ui_bundled/buttons/legacy_toolbar_button.h)<br>[ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_bottom_toolbar.h](//src/ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_bottom_toolbar.h)<br>[ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_new_tab_button.h](//src/ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_new_tab_button.h)<br>[ios/chrome/browser/location_bar/badge/ui/location_bar_badge_view_controller.h](//src/ios/chrome/browser/location_bar/badge/ui/location_bar_badge_view_controller.h) |

> Source page:
> [Toolbar (`2860:29351`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2860-29351)
> (contains showcase frame `Core-components/Toolbar` `2860:29352` and guidance
> frame `Guidance/Toolbar` `3101:8635`). Main components live in the Admin Core
> container
> [Toolbar (`4095:15718`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=4095-15718&m=dev).
>
> Related Bling implementations & helpers:
> [main_toolbar_coordinator.mm](//src/ios/chrome/browser/toolbar/coordinator/main_toolbar_coordinator.mm),
> [toolbar_view_controller.mm](//src/ios/chrome/browser/toolbar/ui/toolbar_view_controller.mm),
> [toolbar_constants.mm](//src/ios/chrome/browser/toolbar/ui/toolbar_constants.mm),
> [toolbar_utils.mm](//src/ios/chrome/browser/toolbar/ui/toolbar_utils.mm),
> [toolbar_button.mm](//src/ios/chrome/browser/toolbar/ui/buttons/toolbar_button.mm),
> [toolbar_button_constants.mm](//src/ios/chrome/browser/toolbar/ui/buttons/toolbar_button_constants.mm),
> [toolbar_button_factory.mm](//src/ios/chrome/browser/toolbar/ui/buttons/toolbar_button_factory.mm),
> [toolbar_buttons_utils.mm](//src/ios/chrome/browser/toolbar/ui/buttons/toolbar_buttons_utils.mm),
> [toolbar_navigation_buttons_container.mm](//src/ios/chrome/browser/toolbar/ui/buttons/toolbar_navigation_buttons_container.mm),
> [toolbar_tab_grid_badge_button.mm](//src/ios/chrome/browser/toolbar/ui/buttons/toolbar_tab_grid_badge_button.mm),
> [vertical_sidebar_view_controller.h](//src/ios/chrome/browser/toolbar/ui/vertical_sidebar_view_controller.h),
> [primary_toolbar_view.mm](//src/ios/chrome/browser/toolbar/legacy/ui_bundled/primary_toolbar_view.mm),
> [primary_toolbar_view_controller.mm](//src/ios/chrome/browser/toolbar/legacy/ui_bundled/primary_toolbar_view_controller.mm),
> [secondary_toolbar_view.mm](//src/ios/chrome/browser/toolbar/legacy/ui_bundled/secondary_toolbar_view.mm),
> [secondary_toolbar_view_controller.mm](//src/ios/chrome/browser/toolbar/legacy/ui_bundled/secondary_toolbar_view_controller.mm),
> [adaptive_toolbar_view_controller.mm](//src/ios/chrome/browser/toolbar/legacy/ui_bundled/adaptive_toolbar_view_controller.mm),
> [toolbar_configuration.mm](//src/ios/chrome/browser/toolbar/legacy/ui_bundled/buttons/toolbar_configuration.mm),
> [legacy_toolbar_button.mm](//src/ios/chrome/browser/toolbar/legacy/ui_bundled/buttons/legacy_toolbar_button.mm),
> [legacy_toolbar_button_factory.mm](//src/ios/chrome/browser/toolbar/legacy/ui_bundled/buttons/legacy_toolbar_button_factory.mm),
> [toolbar_tab_grid_button.mm](//src/ios/chrome/browser/toolbar/legacy/ui_bundled/buttons/toolbar_tab_grid_button.mm),
> [toolbar_progress_bar.mm](//src/ios/chrome/browser/toolbar/legacy/ui_bundled/toolbar_progress_bar.mm),
> [public/toolbar_constants.mm](//src/ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_constants.mm),
> [public/toolbar_utils.mm](//src/ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_utils.mm),
> [tab_group_indicator_view.mm](//src/ios/chrome/browser/toolbar/tab_group/ui/tab_group_indicator_view.mm),
> [tab_group_indicator_constants.mm](//src/ios/chrome/browser/toolbar/tab_group/ui/tab_group_indicator_constants.mm),
> [app_bar_view_controller.mm](//src/ios/chrome/browser/app_bar/ui/app_bar_view_controller.mm),
> [app_bar_constants.mm](//src/ios/chrome/browser/app_bar/ui/app_bar_constants.mm),
> [tab_grid_bottom_toolbar.mm](//src/ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_bottom_toolbar.mm),
> [tab_grid_new_tab_button.mm](//src/ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_new_tab_button.mm),
> [tab_grid_toolbars_utils.mm](//src/ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_utils.mm),
> [tab_grid_constants.mm](//src/ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_constants.mm),
> [location_bar_badge_view_controller.mm](//src/ios/chrome/browser/location_bar/badge/ui/location_bar_badge_view_controller.mm),
> [location_bar_badge_constants.mm](//src/ios/chrome/browser/location_bar/badge/ui/location_bar_badge_constants.mm),
> [location_bar_steady_view.mm](//src/ios/chrome/browser/location_bar/ui_bundled/location_bar_steady_view.mm),
> [uikit_ui_util.mm](//src/ios/chrome/browser/shared/ui/util/uikit_ui_util.mm),
> and
> [semantic_color_names.h](//src/ios/chrome/common/ui/colors/semantic_color_names.h).

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes:

- **`Toolbar`** (`2851:8147`, component set): `Type` (`Top` | `Top Fullscreen` |
  `Bottom` | `Tab Switcher` | `iPad - Fullscreen` | `iPad`), plus per-variant
  boolean properties:
  - `Type=Top`: `cancelButton` (`false`), `statusBar` (`true`), `tgIndicator`
    (`false`).
  - `Type=Top Fullscreen`: `incognitoIcon` (`false`), `secureWebsite` (`false`),
    `statusBar` (`true`).
  - `Type=Bottom`: `cancelButton` (`false`), `homeIndicator` (`false`),
    `omnibox` (`true`).
  - `Type=Tab Switcher`: `addButton` (`true`), `leftActionList` (`false`),
    `leftButton` (`true`), `rightActionList` (`false`), `rightButton` (`true`).
  - `Type=iPad - Fullscreen`: `incognitoIcon` (`false`), `secureWebsite`
    (`false`).
  - `Type=iPad`: `omnibox` (`true`).
- **`.base.toolbar-buttons`** (`20981:138923`, component set): `Variant`
  (`Default` | `Destructive` | `Disabled`) × `Type Weight` (`Semibold` |
  `Regular`).
- **`.base.toolbar-icon-button`** (`20981:139808`, component set): `Variant`
  (`Primary` | `Primary Squared` | `Secondary` | `Disabled` | `Incognito`).
- **`.base.toolbar-action-list`** (`21032:54913`, standalone component): no
  variant axes; boolean properties `prop1Action` (`true`), `prop2Action`
  (`true`), `prop3Action` (`true`), `separator` (`true`), `lastAction` (`true`).
- **`.base.toolbar-action-item`** (`21032:51602`, component set): `Variant`
  (`Default` | `Destructive`), plus boolean properties `leading` (`true`),
  `trailing` (`false`, on `Variant=Default` only).
- **`.base.toolbar-badge`** (`22501:62985`, component set): `Variant` (`Icon` |
  `Text`), plus boolean property `seal` (`true`, on `Variant=Icon` only).

| Feature / Variant                                    | Figma Component                                                                                                                                           | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                |
| :--------------------------------------------------- | :-------------------------------------------------------------------------------------------------------------------------------------------------------- | :--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **iPhone top toolbar (steady)**                      | `Toolbar` (`Type=Top`, `cancelButton=false`)                                                                                                              | **Next IA** (default, `kChromeNextIa`): `ToolbarViewController` (`initInIncognito:topPosition:YES`) with `hasOmnibox = YES`, leading `_leadingShareButton` (5-button layout) or `_navigationButtonsContainer`, center `_locationBarContainer`, and trailing `_toolsMenuButton`.<br>**Legacy**: `PrimaryToolbarViewController` / `PrimaryToolbarView` in split toolbar mode (`locationBarContainer` spans full width)                                                                                                                                       |
| **iPhone top toolbar (focused / editing)**           | `Toolbar` (`Type=Top`, `cancelButton=true`)                                                                                                               | **Next IA**: Focusing the omnibox opens the Composebox (`showComposebox`) rather than expanding a cancel button in `ToolbarViewController`.<br>**Legacy**: `PrimaryToolbarViewController` calls `expandLocationBar` + `showCancelButton`, revealing `cancelButton` (`LegacyToolbarButtonFactory.cancelButton`) beside the expanded `locationBarContainer`                                                                                                                                                                                                  |
| **iPhone top toolbar (fullscreen / collapsed)**      | `Toolbar` (`Type=Top Fullscreen`, `incognitoIcon`, `secureWebsite`)                                                                                       | **Next IA**: `ToolbarViewController` (`updateForFullscreenProgress:0.0`) shrinks `_locationBarContainer` and fades/scales buttons (`kTopToolbarIPhonePortraitHeightFullscreen`); with `kGlassToolbar`, collapses the floating `UIGlassEffect` capsule around `_textOnlyLocationBarViewController`.<br>**Legacy**: `PrimaryToolbarViewController` collapses to `ToolbarCollapsedHeight(...)`, fades location bar background alpha to `0`, and activates `collapsedToolbarButton`                                                                            |
| **iPhone bottom toolbar (with omnibox)**             | `Toolbar` (`Type=Bottom`, `omnibox=true`, `cancelButton`, `homeIndicator`)                                                                                | **Next IA**: `ToolbarViewController` (`topPosition:NO`, `hasOmnibox = YES`) renders the location bar + leading/trailing buttons (no `+` New Tab button; persistent bottom navigation moves to `AppBarViewController`).<br>**Legacy**: `SecondaryToolbarViewController` / `SecondaryToolbarView` stacks `locationBarContainer` above the 5-button `buttonStackView` (Back, Forward, New Tab `+`, Tab Grid, Tools Menu)                                                                                                                                      |
| **iPhone bottom toolbar (buttons only, no omnibox)** | `Toolbar` (`Type=Bottom`, `omnibox=false`)                                                                                                                | **Next IA**: `ToolbarViewController` (`topPosition:NO`, `hasOmnibox = NO`) hides all elements; bottom navigation buttons are hosted by `AppBarViewController` (`AppBarView`) instead.<br>**Legacy**: `SecondaryToolbarView` with `locationBarView = nil` shows only `buttonStackView` (Back, Forward, New Tab `+`, Tab Grid, Tools Menu)                                                                                                                                                                                                                   |
| **iPad / unsplit toolbar (steady)**                  | `Toolbar` (`Type=iPad`, `omnibox=true`)                                                                                                                   | **Next IA**: `ToolbarViewController` (`topPosition:YES`) in Regular×Regular size class shows leading (`_backButton`, `_forwardButton`, `_reloadButton`/`_stopButton`), centered `_locationBarContainer` (capped at `600pt` when `!IsNextOldDesignEnabled()`), and trailing (`_assistantButton`, `_trailingShareButton`, `_tabGridButton`, `_toolsMenuButton`).<br>**Legacy**: `PrimaryToolbarView` in non-split mode shows leading (`back`, `forward`, `stop`/`reload`), contracted `locationBarContainer`, and trailing (`share`, `tabGrid`, `toolsMenu`) |
| **iPad fullscreen / collapsed toolbar**              | `Toolbar` (`Type=iPad - Fullscreen`, `incognitoIcon`, `secureWebsite`)                                                                                    | **Next IA**: `MainToolbarCoordinator.collapsedPrimaryToolbarHeight` returns `kTopToolbarIPadHeightFullscreen` (`20pt`) when `CanShowTabStrip(...)` is true.<br>**Legacy**: `PrimaryToolbarViewController` collapses to `ToolbarCollapsedHeight(...)` (`20pt` at default Dynamic Type) with `collapsedToolbarButton` active                                                                                                                                                                                                                                 |
| **Tab Group indicator strip**                        | `Toolbar` (`Type=Top`, `tgIndicator=true`)                                                                                                                | `TabGroupIndicatorView` embedded above `_locationBarContainer` in both `ToolbarViewController` (`setTabGroupIndicatorView:`) and `PrimaryToolbarView` (`setTabGroupIndicatorView:`), displaying colored dot, group title, optional shared `facePileView`, and native `UIMenu` on tap                                                                                                                                                                                                                                                                       |
| **Incognito browsing mode**                          | `Toolbar` (Incognito variable mode on showcase instances; `incognitoIcon=true` on fullscreen variants); `.base.toolbar-icon-button` (`Variant=Incognito`) | **Next IA**: `ToolbarViewController` (`initInIncognito:YES`) uses `kStaticGrey900Color` (or `0.75` black glass tint) for location bar and element backgrounds.<br>**Legacy**: `ToolbarConfiguration` (`ToolbarStyle::kIncognito`) uses `kStaticGrey900Color` for `locationBarBackgroundColor`.<br>**Tab Grid**: `TabGridNewTabButton` (`TabGridPageIncognitoTabs`) sets a white capsule fill with black `+` icon                                                                                                                                           |
| **Tab Switcher bottom toolbar**                      | `Toolbar` (`Type=Tab Switcher`, `leftButton`, `addButton`, `rightButton`, `leftActionList`, `rightActionList`)                                            | `TabGridBottomToolbar` (`UIToolbar` container) shows compact mode (`_smallNewTabButton` + `_doneButton`), selection mode (`_closeTabsButton`, `_shareButton`, `_addToButton` with `UIMenu`), or floating mode (`_largeNewTabButton` on regular/landscape layouts). Under `kChromeNextIa`, hidden in normal mode when `AppBarViewController` is visible                                                                                                                                                                                                     |
| **Tab Switcher text pill buttons**                   | `.base.toolbar-buttons` (`Variant=Default` \| `Destructive` \| `Disabled` × `Type Weight=Semibold` \| `Regular`)                                          | `TabGridBottomToolbar` (`createButtonWithTitle:image:targetSelector:`): iOS 26 `prominentGlassButtonConfiguration` / `glassButtonConfiguration` (`UIButtonConfiguration`), with `_doneButton` using `boldSystemFontOfSize:17` and `role = UIButtonRolePrimary`, and `_closeTabsButton` / `_addToButton` using `systemFontOfSize:17`                                                                                                                                                                                                                        |
| **Tab Switcher icon / New Tab buttons**              | `.base.toolbar-icon-button` (`Variant=Primary` \| `Primary Squared` \| `Secondary` \| `Disabled` \| `Incognito`)                                          | `TabGridNewTabButton` (`UIButtonConfiguration.glassButtonConfiguration` on iOS 26+): `Regular` tabs = capsule (`kStaticBlue400Color`), `TabGroups` = rounded square (`10pt` radius, `kStaticBlue400Color`), `Incognito` = white capsule (`UIColor.whiteColor`), disabled via `enabled = NO`. Selection-mode `_shareButton` uses `TabGridBottomToolbar`'s glass button configuration (`Secondary`)                                                                                                                                                          |
| **Tab Switcher action list / menu**                  | `.base.toolbar-action-list` + `.base.toolbar-action-item` (`Variant=Default` \| `Destructive`, `leading`, `trailing`)                                     | Native UIKit `UIMenu` attached to `_addToButton.menu` and Tab Grid overflow button (`CreateTabGridOverflowMenu`), with `UIMenuOptionsDisplayInline` dividers and `UIMenuElementAttributesDestructive` items                                                                                                                                                                                                                                                                                                                                                |
| **Location bar / toolbar badge**                     | `.base.toolbar-badge` (`Variant=Icon` \| `Text`, `seal=true`)                                                                                             | `LocationBarBadgeViewController`: animated capsule button (`_buttonContainer`) inside the location bar that expands from icon-only (`kCollapsed`) to icon + label (`kExpanded`, e.g., Reader Mode chip) and supports `kHighlighted` blue fill and a `6pt` blue unread dot (`_unreadIndicatorView`)                                                                                                                                                                                                                                                         |
| **iOS 26 Liquid Glass browser toolbar**              | *(Not modeled in Figma for browser `Top`/`Bottom`/`iPad`)*                                                                                                | `ToolbarViewController` when `IsGlassToolbarEnabled()` (`kGlassToolbar`, disabled by default, iOS 26+): floating pill `UIVisualEffectView` with `UIGlassEffectStyleRegular` that wraps location bar + buttons and shrinks into a centered pill on scroll                                                                                                                                                                                                                                                                                                   |
| **Conjoined Back/Forward pill**                      | *(Not modeled in Figma)*                                                                                                                                  | `ToolbarNavigationButtonsContainer` (when `!IsNextOldDesignEnabled()`): wraps `_backButton` and `_forwardButton` in a shared pill/squircle background that dynamically expands when Forward becomes enabled                                                                                                                                                                                                                                                                                                                                                |
| **Page load progress bar**                           | *(Not modeled in Figma)*                                                                                                                                  | `ToolbarProgressBar` (`2pt` height) anchored to bottom of top toolbar / top of bottom toolbar (or inside `_locationBarContentView` when `kGlassToolbar` is enabled)                                                                                                                                                                                                                                                                                                                                                                                        |
| **Default browser banner promo**                     | *(Not modeled in Figma)*                                                                                                                                  | `BannerPromoView` (`kToolbarPromoBannerHeight = 50pt`) embedded in `ToolbarViewController` and `PrimaryToolbarView`                                                                                                                                                                                                                                                                                                                                                                                                                                        |
| **Keyboard-attached collapsed bottom toolbar**       | *(Not modeled in Figma)*                                                                                                                                  | `ToolbarViewController` (`setLocationIndicatorVisible:forNotification:`) and `SecondaryToolbarViewController` (`locationIndicatorActive`) collapse the bottom omnibox above the software keyboard with an outer hairline separator                                                                                                                                                                                                                                                                                                                         |
| **IPH highlight & blue dot badges**                  | *(Not modeled in Figma)*                                                                                                                                  | `ToolbarButton.iphHighlighted` (blue gradient via `CreateIPHGradientView()`) / `hasBlueDot` (`ConfigureAndAddBlueDotView`) and `LegacyToolbarButton.spotlightView` (`38×38pt`, `7pt` radius, `kBlueColor`) / `6pt` `kBlue600Color` blue dot                                                                                                                                                                                                                                                                                                                |
| **Gemini / Assistant toolbar button**                | *(Not modeled in Figma)*                                                                                                                                  | `ToolbarButtonFactory.makeAssistantButton` (`_assistantButton`, visible in Regular×Regular on iPad with `showsActiveHighlight` circular fill)                                                                                                                                                                                                                                                                                                                                                                                                              |
| **Folded vertical sidebar (iPhone Duo)**             | *(Not modeled in Figma)*                                                                                                                                  | `VerticalSidebarViewController` hosts Back, Forward, Assistant, New Tab, Tab Grid, and Tools Menu buttons in the system vertical bar column while hiding them in `ToolbarViewController` / `AdaptiveToolbarViewController`                                                                                                                                                                                                                                                                                                                                 |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

Bling currently maintains both the default Next IA browser toolbar
(`ToolbarViewController`, with `kNextOldDesign` and `kFiveButtonAppBarLayout`
enabled by default and `kGlassToolbar` opt-in on iOS 26+) and the legacy
adaptive toolbar (`PrimaryToolbarView` / `SecondaryToolbarView`), plus separate
implementations for `TabGridBottomToolbar` and `LocationBarBadgeViewController`.
Values verified in code are marked ✓ (match) or ⚠ (mismatch).

| Design Attribute                                                                         | Figma Design Token                                                                                                                                                                                                                                                                                                                                                                                              | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                      |
| :--------------------------------------------------------------------------------------- | :-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Toolbar Surface Background (Normal)**                                                  | `bling/sys/background/grouped/secondary` (`#FFFFFF` light)                                                                                                                                                                                                                                                                                                                                                      | `ToolbarViewController` & `ToolbarConfiguration`: `kBackgroundColor` (`#FFFFFF` light / `#353739` dark) ✓; NTP iPhone uses `kNewTabPageBackgroundColor` (`#E9EEF6` / `#282A2C`) or `NewTabPageColorPalette.primaryColor`; `kGlassToolbar` uses `clearColor` with `UIGlassEffectStyleRegular`                                                                                                                                                                                                                                                                                                                                                                                                     |
| **Toolbar Surface Background (Incognito)**                                               | `bling/sys/background/grouped/secondary` resolves to `#33373A` in Incognito showcase instances                                                                                                                                                                                                                                                                                                                  | `kBackgroundColor` dark (`#353739`) ⚠ (`ToolbarConfiguration` uses `kBackgroundColor` under forced dark `UIUserInterfaceStyleDark`; legacy `kIncognitoToolbarBackgroundColor = 0x505050` constant is unused)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     |
| **Omnibox / Location Bar Pill Fill (Normal / Incognito)**                                | `bling/sys/background/grouped/tertiary` (`#E8EAED` light / `#5F6367` Incognito), radius `bling/shape/corner-radius/fully-rounded` (`999px`)                                                                                                                                                                                                                                                                     | **Next IA (`kNextOldDesign`) & Legacy**: `kTextfieldBackgroundColor` (`#E8EAED` light / `#5F6367` dark) ✓ normal; `kStaticGrey900Color` (`#202124`) Incognito ⚠ (Figma Incognito uses `#5F6367` for the omnibox pill and `#202124` on inner layers).<br>**Next IA (`!kNextOldDesign`)**: `kStaticGrey300Color` (`#DADCE0` light) / `kStaticGrey700Color` (`#5F6368` dark) / `kStaticGrey900Color` (Incognito) ⚠.<br>**Glass (`kGlassToolbar`)**: white 80% (light) / black 50% (dark) / black 75% (Incognito).<br>**Corner radius**: dynamic `locationBarHeight / 2.0` (pill) ✓                                                                                                                  |
| **Toolbar Edge Separator**                                                               | *(None rendered on `Type=Top`, `Bottom`, or `iPad`)*                                                                                                                                                                                                                                                                                                                                                            | `1px` (`AlignValueToUpperPixel(0.1)`) hairline in `kToolbarShadowColor` (`#000000` @ 20% light / `#000000` @ 90% dark) on inner edge (and outer edge when bottom toolbar is keyboard-attached); hidden when `kGlassToolbar` is enabled ⚠                                                                                                                                                                                                                                                                                                                                                                                                                                                         |
| **Top Toolbar Height (iPhone Portrait)**                                                 | `103px` total (`59px` top padding for status bar + `36px` omnibox + `8px` bottom padding = `44px` below status bar)                                                                                                                                                                                                                                                                                             | **Next IA**: `kTopToolbarIPhonePortraitHeight = 54pt` (`46pt` location bar + `8pt` padding) ⚠; `kGlassToolbar`: `60pt` glass capsule + `2 × 5pt` margin = `70pt` ⚠.<br>**Legacy**: `kPrimaryToolbarWithOmniboxHeight = 50pt` at default Dynamic Type (`36pt` location bar + `14pt` vertical margins), scaling with Dynamic Type (`Large`–`AX1`) ⚠                                                                                                                                                                                                                                                                                                                                                |
| **Top Toolbar Height (iPad / Unsplit)**                                                  | `Type=iPad`: `56px` (`36px` omnibox + `10px` top/bottom padding)                                                                                                                                                                                                                                                                                                                                                | **Next IA**: `kToolbarHeight = 62pt` (`42pt` location bar + `10pt` top/bottom padding) ⚠; `kGlassToolbar`: `70pt`.<br>**Legacy**: `50pt` + `kTopToolbarUnsplitMargin` (`6pt`) = `56pt` at default Dynamic Type ✓                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 |
| **Fullscreen Collapsed Height (iPhone / iPad)**                                          | `Type=Top Fullscreen`: `81px` total (`59px` top + `18px` URL + `4px` bottom = `22px` below status bar).<br>`Type=iPad - Fullscreen`: `20px` (`1px` vertical padding + `18px` URL)                                                                                                                                                                                                                               | **iPad**: `kTopToolbarIPadHeightFullscreen = 20pt` (Next IA) ✓; `kLegacyToolbarHeightFullscreen = 20pt` (Legacy, Dynamic Type scaled) ✓.<br>**iPhone**: `kTopToolbarIPhonePortraitHeightFullscreen = 32pt` (Next IA portrait) / `kToolbarHeightFullscreen = 40pt` (landscape) / `34pt` (`38pt - 4pt` margin in Glass mode) ⚠; Legacy `20pt` base scaled by Dynamic Type (`ToolbarCollapsedHeight`) ⚠                                                                                                                                                                                                                                                                                             |
| **Bottom Toolbar Height (iPhone)**                                                       | `Type=Bottom`: `131px` with omnibox (`10px` top + `36px` omnibox + `12px` gap + `36px` actions + `37px` bottom padding); `83px` without omnibox (`10px` top + `36px` actions + `37px` bottom)                                                                                                                                                                                                                   | **Next IA**: `ToolbarViewController` (`62pt` / `54pt` when hosting omnibox, no bottom action row) + separate `AppBarViewController` (`68pt` in 5-button layout / `77pt` default, including `13pt` home indicator inset) ⚠.<br>**Legacy**: `SecondaryToolbarView`: `44pt` (`kSecondaryToolbarWithoutOmniboxHeight`) without omnibox, or `44pt + 50pt = 94pt` above safe area with omnibox (`8pt` top margin + `36pt` omnibox + `6pt` gap + `44pt` buttons) ⚠                                                                                                                                                                                                                                      |
| **Horizontal Outer Margins & Button Gaps**                                               | `Type=Top` & `Type=Bottom`: `10px` horizontal padding (`bling/shape/spacing/10`).<br>`Type=iPad`: `16px` horizontal padding (`spacing/16`), `24px` gap between buttons and around omnibox (`spacing/24`)                                                                                                                                                                                                        | **Next IA (`kNextOldDesign`)**: `kLegacyOutsideMargin = 10pt` ✓, button spacing `kLegacyStackViewSpacing = 14pt` ⚠, iPad omnibox-to-stack gap `15pt` ⚠.<br>**Next IA (`!kNextOldDesign`)**: iPad `16pt` ✓ outer margin / `40pt` ⚠ omnibox gap; iPhone portrait `9pt` (`15pt` glass); iPhone landscape `46pt`; button spacing `9pt` ⚠.<br>**Legacy**: `kAdaptiveToolbarMargin = 10pt` ✓, stack spacing `11pt` ⚠, contracted omnibox margin `15pt` ⚠                                                                                                                                                                                                                                               |
| **Browser Toolbar Button Size & Icon Size**                                              | `Type=Bottom` & `Type=iPad` icons: `30×30px` box with `Symbols/Medium (Medium)` (`22/20px`, weight `510`).<br>`Type=Bottom` `+` button: `36×36px` circle (`bling/sys/background/grouped/tertiary` `#E8EAED`).<br>Omnibox RHS icon: `24×24px` box, `Symbols/Small (Medium)` (`19/22px`, weight `510`)                                                                                                            | **Next IA**: `ToolbarButton` is `38×38pt` (`kToolbarButtonSize`); symbols are `23pt` (`kFiveButtonLayoutSymbolPointSize`, default), `24pt` (`kLegacySymbolPointSize`), or `19pt` (`kDefaultSymbolPointSize`) ⚠; square corner radius `13pt` in compact width or circular (`19pt`) in glass/wide layouts.<br>**Legacy**: `LegacyToolbarButton` is `44×44pt` (`kAdaptiveToolbarButtonWidth`/`Height`) with `24pt` symbols (`kSymbolToolbarPointSize`) ⚠; `openNewTabButton` renders palette-tinted `plus.circle.fill` (`24pt`, `kGrey600Color` on `locationBarBackgroundColor`) ⚠.<br>**App Bar (5-button)**: `24pt` Medium symbols, `36×36pt` circle behind `+` (`black @ 7%` light / `25%` dark) |
| **Browser Toolbar Icon Tint (Enabled / Disabled)**                                       | Enabled: `bling/sys/action/level-6` (`#80868B` light / `#E8EAED` Incognito; `Type=Bottom` applies `opacity: 0.8` on Back, Tab Grid, Ellipsis ⚠).<br>Disabled (`arrow.forward`): `bling/sys/text/quaternary` (`#3C3C433D` light / `#83838E99` Incognito)                                                                                                                                                         | **Next IA (`kNextOldDesign`) & Legacy**: `kToolbarButtonColor` (`#80868A` light / `#E8EAED` dark) ✓ (within 1 hex step; no 80% opacity on enabled buttons ⚠).<br>**Next IA (`!kNextOldDesign`)**: `kSolidBlackColor` (`#000000` light / `#FFFFFF` dark) ⚠.<br>**Disabled**: `ToolbarButton` multiplies tint by `kDisabledOpacity = 0.4` (`40%`) ⚠; `LegacyToolbarButton` relies on `UIButtonTypeSystem` automatic dimming                                                                                                                                                                                                                                                                        |
| **Tab Count Badge Typography (`square.number`)**                                         | `Type=Bottom`: `SF Pro Rounded Semibold`, `12/22px`, tracking `-0.408px`, color `bling/sys/action/level-6` (`#80868B`).<br>`Type=iPad`: `SF Pro Rounded Bold`, `12/22px`, tracking `-0.408px`                                                                                                                                                                                                                   | `TextForTabCount`: `SF Pro Rounded` (`UIFontDescriptorSystemDesignRounded`), weight `Heavy` (`kFiveButtonAppBarLayout`) or `Bold` (`Black`/`Heavy` with Bold Text a11y), kerning `-0.8` ⚠; font size `13pt` (`kTabGridButtonFontSize` in Legacy & `kNextOldDesign`) or `11pt` (`kTabGridFontSize` in Next IA & App Bar) ⚠                                                                                                                                                                                                                                                                                                                                                                        |
| **Omnibox URL Typography (Expanded / Fullscreen)**                                       | Expanded: `Body/Large (Regular)` (`SF Pro`, `17/22px`, tracking `-0.43px`, `bling/sys/text/primary` `#000000`).<br>Fullscreen: `Footnote/Footnote (Regular)` (`SF Pro`, `13/18px`, tracking `-0.08px`, `#000000`) + optional `14×14px` incognito icon and `10px` Medium `info.circle`                                                                                                                           | `LocationBarSteadyView`: `UIFontTextStyleBody` (`17pt` Regular, Dynamic Type scaled) ✓ or `UIFontTextStyleCallout` Medium (`16pt`), scaled by `0.75×` (`kSmallerLocationLabelFontMultiplier`) when collapsed/fullscreen (~`12.75pt`) ⚠; incognito icon `15pt` (`kIncognitoImageSize`) ⚠                                                                                                                                                                                                                                                                                                                                                                                                          |
| **Cancel Button (`Type=Top` / `Bottom`)**                                                | `SF Pro Regular`, `15/20px`, tracking `-0.25px`, `bling/sys/action/secondary` (`#1A73E8`), padding `7px` V / `8px` H, `Elevation +18` (`0 2px 20px #0000000F`)                                                                                                                                                                                                                                                  | `LegacyToolbarButtonFactory.cancelButton`: `systemFontOfSize:15` (`kLocationBarFontSize`) ✓, `kBlueColor` (`#1A73E8` light / `#8AB4F8` dark) ✓, horizontal inset `8pt` (`kCancelButtonHorizontalInset`) ✓, no drop shadow ⚠ (not used in Next IA `ToolbarViewController`)                                                                                                                                                                                                                                                                                                                                                                                                                        |
| **Tab Group Indicator Strip (`tgIndicator`)**                                            | `bling/sys/background/grouped/secondary`, `7px` V padding, `12px` dot, `4px` dot-to-title gap, `8px` gap to `20×20px` avatars; title `bling/font/font-family/tab` (`SF Pro Text:Medium` `14/20px`, `-0.17px`, `bling/sys/text/primary-low` `#5F6367`)                                                                                                                                                           | `TabGroupIndicatorView`: `kTabGroupIndicatorHeight = 36pt`, `12pt` colored dot (`kTabGroupIndicatorColoredDotSize`) ✓, `5pt` stack spacing (`kTabGroupIndicatorSeparationMargin`) ⚠, `24pt` horizontal margin; title uses `UIFontTextStyleSubheadline` (`15pt` Regular, Dynamic Type scaled) in `kTextPrimaryColor` (`#000000` / `#FFFFFF`) ⚠                                                                                                                                                                                                                                                                                                                                                    |
| **Tab Switcher Toolbar Container (`Type=Tab Switcher`)**                                 | `375×102px`, `24px` top / `34px` bottom / `16px` H padding, `44px` button row, `backdrop-blur: 4px`, gradient `fade-1-start` (`#00000000`) → `fade-1-end` (`#000000`)                                                                                                                                                                                                                                           | `TabGridBottomToolbar`: `kTabGridBottomToolbarHeight = 44pt` above safe area ✓, `16pt` H padding on iOS 26+ (`12pt` pre-iOS 26) ✓; on iOS 26+ background scrim is omitted (system Liquid Glass floats directly over grid) ⚠; pre-iOS 26 uses `UIBlurEffectStyleSystemUltraThinMaterialLight` + `black @ 75%` or `kGridBackgroundColor`                                                                                                                                                                                                                                                                                                                                                           |
| **Tab Switcher Text Pill Button (`.base.toolbar-buttons`)**                              | `44px` tall, pill (`999px`), `11px` V / `12px` H padding, dark `Liquid-glass-s` (`clear-s` + `Elevation +13`), `Body/Large` (`17/22px`, `Semibold` or `Regular`): `Default`/`Disabled` `#FFFFFF` (`opacity: 0.5` when disabled), `Destructive` raw `#FF6D6B` ⚠                                                                                                                                                  | `TabGridBottomToolbar`: `44pt` tall (`kButtonHeight`) ✓, `minWidth = 44pt` on iOS 26+, `UIButtonConfiguration.prominentGlassButtonConfiguration` / `glassButtonConfiguration` (system Liquid Glass), `systemFontOfSize:17` / `boldSystemFontOfSize:17` ✓; pre-iOS 26 plain white text buttons (no destructive red styling on `_closeTabsButton` ⚠)                                                                                                                                                                                                                                                                                                                                               |
| **Tab Switcher Icon / New Tab Button (`.base.toolbar-icon-button`)**                     | `38×38px`, pill (`999px`) or `10px` (`Primary Squared`): `Primary` / `Primary Squared` fill `bling/ref/color/static/blue/350` (`#60ABFF`) + `22px` Medium icon (`#262626`, overridden to `#000000` in `Toolbar`) + `Elevation +18`; `Incognito` fill `#FFFFFF` + `#000000` `22px` icon; `Secondary` dark `Liquid-glass-s` + `#FFFFFF` `19px` icon; `Disabled` `#BDC1C6` + `Liquid-glass-s` @ `50%` opacity      | `TabGridNewTabButton`: `kSmallSize = 38pt` ✓ (plus `44pt` floating iPhone / `52pt` floating iPad), `kSquareCornerRadius = 10pt` ✓ for Tab Groups, `kStaticBlue400Color` (`#669DF6`) ⚠ for Regular/Tab Groups and `UIColor.whiteColor` ✓ for Incognito, `UIColor.blackColor` icon at `24pt` (`kSmallSymbolSize`) ⚠ (`28pt`/`34pt` floating), `UIButtonConfiguration.glassButtonConfiguration` on iOS 26+. `_shareButton` uses `kSymbolActionPointSize = 18pt` ⚠                                                                                                                                                                                                                                   |
| **Tab Switcher Action List (`.base.toolbar-action-list` & `.base.toolbar-action-item`)** | `250px` wide, `36px` outer / `34px`–`32px` glass radii, padding `24px` L / `20px` R / `20px` V, `20px` row gap, dark `Liquid-glass-s` + `Elevation +13`; rows `206×22px`: `20px` leading `19px` Regular icon, `16px` gap, `17/22px` Regular label (`#FFFFFF` default, `bling/sys/background/iOS-system/red` `#FF4245` destructive), `14px` Semibold trailing `chevron.right`, `1px` `separator-vibrant` divider | System-rendered UIKit `UIMenu` (`CreateTabGridOverflowMenu` / `_addToButton.menu`) with native iOS 26 Liquid Glass popover chrome, dynamic sizing, and `UIMenuElementAttributesDestructive` system red styling                                                                                                                                                                                                                                                                                                                                                                                                                                                                                   |
| **Location Bar Badge (`.base.toolbar-badge`)**                                           | `26px` tall (`26×26px` `Icon`, `185×26px` `Text`), radius `24px`, fill `bling/ref/color/iOS/white` (`#FFFFFF`), `13px` Medium blue icon (`bling/sys/background/iOS-system/blue` `#0088FF`), `8px` gap, `5px` L / `14px` R padding, `Footnote (Regular)` (`13/18px`, `#000000`); optional `16px` blue `seal.fill` + `10px` Bold `"N"` seal at `(18, -3)`                                                         | `LocationBarBadgeViewController`: height `0.72 ×` location bar height (~`26pt` in `36pt` bar ✓, ~`30–33pt` in `42–46pt` Next IA bar ⚠), capsule radius `height / 2`, shadow `0 3px 5px #000000 @ 9%`, fill `kBackgroundColor` (single) or `clearColor` (unified/Next IA) ⚠, `15pt` Regular icon (`kBadgeSymbolPointSize`) ⚠ in `kBlue600Color` (`#1A73E8`) ⚠ or IPH gradient, `UIFontTextStyleFootnote` (`13pt` Regular, capped at `AX1`) ✓; unread indicator is a `6pt` plain `kBlueColor` dot (no `"N"` seal) ⚠                                                                                                                                                                                |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. Next IA (`ToolbarViewController` + `AppBarViewController`) is default on HEAD, while Figma still models the legacy split-toolbar paradigm

- **Figma**: Models the legacy two-bar browser layout in `Toolbar`
  (`2851:8147`): `Type=Top` (full-width omnibox), `Type=Bottom` (optional
  omnibox above a 5-button row with a centered circular `+` New Tab button), and
  `Type=iPad` (single bar with Back, Forward, Reload, Omnibox, Share, Tab Grid,
  Ellipsis).
- **Bling**: On HEAD, `kChromeNextIa`, `kNextOldDesign`, and
  `kFiveButtonAppBarLayout` are all `FEATURE_ENABLED_BY_DEFAULT`. Instead of
  `PrimaryToolbarView` + `SecondaryToolbarView`, `MainToolbarCoordinator`
  instantiates two unified `ToolbarViewController` instances (`topPosition:YES`
  and `NO`), moves persistent iPhone navigation (including the New Tab `+`
  button) into a separate `AppBarViewController`
  (`ios/chrome/browser/app_bar/`), and removes the New Tab button and inline
  omnibox Cancel button from `ToolbarViewController` entirely (focusing the
  omnibox launches the Composebox). The legacy `PrimaryToolbarView` /
  `SecondaryToolbarView` stack now serves only as the `!IsChromeNextIaEnabled()`
  fallback.

### 2. Divergent iOS 26 Liquid Glass coverage between Figma and Bling

- **Figma**: Although the Admin Core container header (`4095:15718`) carries
  `PRODUCTION STATUS: IOS26` (while showcase `2860:29352` still shows
  `FULLY LAUNCHED`), only `Type=Tab Switcher` and its `.base.toolbar-*`
  sub-components use iOS 26 Liquid Glass materials. All browser toolbar variants
  (`Type=Top`, `Top Fullscreen`, `Bottom`, `iPad`, `iPad - Fullscreen`) still
  use flat opaque surfaces (`bling/sys/background/grouped/secondary`).
- **Bling**: `TabGridBottomToolbar` and `TabGridNewTabButton` already adopt
  native iOS 26 `UIButtonConfiguration` Liquid Glass buttons on iOS 26+, and
  omit custom background scrims so buttons float directly over the grid. For the
  browser toolbar, Bling implements a floating capsule Liquid Glass bar behind
  `kGlassToolbar` (`FEATURE_DISABLED_BY_DEFAULT`, iOS 26+) using
  `UIGlassEffectStyleRegular`, `60pt` expanded / `38pt` collapsed height,
  dynamic horizontal pill collapse around a text-only location bar, and
  inset-interpolated button fades—none of which is modeled in Figma.

### 3. Tab Switcher toolbar, action menus, and location bar badges are separate architectures in Bling

- **Figma**: Consolidates the browser toolbar (`Top`, `Bottom`, `iPad`), the Tab
  Switcher bottom bar (`Type=Tab Switcher`), floating pop-up menus
  (`.base.toolbar-action-list` / `.base.toolbar-action-item`), and location-bar
  contextual badges (`.base.toolbar-badge`) under the single `Toolbar` Admin
  Core container (`4095:15718`).
- **Bling**: These belong to three independent subsystems:
  - Browser toolbar: `ios/chrome/browser/toolbar/ui/` (and
    `legacy/ui_bundled/`).
  - Tab Switcher toolbar: `TabGridBottomToolbar` (wrapping a UIKit `UIToolbar`)
    and `TabGridNewTabButton` in `tab_switcher/ui_bundled/tab_grid/toolbars/`,
    using native `UIMenu` (`CreateTabGridOverflowMenu`, `_addToButton.menu`) for
    action lists rather than custom floating list views.
  - Location bar badge: `LocationBarBadgeViewController` inside
    `ios/chrome/browser/location_bar/badge/`, hosted inside the location bar's
    leading area rather than the toolbar container.

### 4. Fixed Figma dimensions vs. Dynamic Type scaling and multi-layout sizing in Bling

- **Figma**: Uses fixed heights (`36px` omnibox, `44px` top content area,
  `30×30px` browser icons, `38×38px` tab-grid icon buttons, `26px` badges) and
  bakes OS safe-area chrome (`59px` `Status-bar`, `37px` bottom `Home-indicator`
  inset) directly into `Toolbar` variants.
- **Bling**: Constrains toolbars to `safeAreaLayoutGuide` (never drawing the
  status bar or home indicator). Legacy toolbar heights dynamically interpolate
  with Dynamic Type from `UIContentSizeCategoryLarge` to
  `AccessibilityExtraLarge` (`ToolbarExpandedHeight` /
  `ToolbarCollapsedHeight`), Next IA uses taller `54pt`/`62pt` bars with
  `46pt`/`42pt` location bars and `38×38pt` buttons, `TabGridNewTabButton`
  adapts across `38pt` (compact), `44pt` (floating iPhone), and `52pt` (floating
  iPad), and `LocationBarBadgeViewController` sizes its capsule proportionally
  (`0.72 ×` location bar height).

### 5. Button sizing, touch target, and navigation grouping differences

- **Figma**: Browser action icons (`arrow.backward`, `arrow.forward`,
  `arrow.clockwise`, `square.and.arrow.up`, `square.number`, `ellipsis`) are
  modeled at `30×30px` in `Type=Bottom` and `Type=iPad` (below iOS HIG's
  `44×44pt` minimum touch target), with Back and Forward always rendered as
  separate peer icons.
- **Bling**: `LegacyToolbarButton` enforces `44×44pt` hit areas
  (`kAdaptiveToolbarButtonWidth`/`Height`). Next IA `ToolbarButton` is `38×38pt`
  (`kToolbarButtonSize`)—and when `!IsNextOldDesignEnabled()`, conjoins Back and
  Forward inside `ToolbarNavigationButtonsContainer` so the Forward button
  animates into view only when `canGoForward` is true.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. Missing features and states in Figma

- **Page load progress bar (`ToolbarProgressBar`)**: Bling renders a `2pt`
  loading bar along the toolbar edge (or bottom of `_locationBarContentView` in
  Glass mode); absent from Figma.
- **Loading `Stop` (`xmark`) button swap**: On iPad/wide layouts, Bling swaps
  `reloadButton` (`arrow.clockwise`) for `stopButton` (`xmark`) while a page is
  loading; Figma only shows `arrow.clockwise`.
- **Default browser banner promo (`BannerPromoView`)**: A `50pt` animated promo
  strip embedded in the top toolbar (`ToolbarViewController` /
  `PrimaryToolbarView`) is not modeled in Figma.
- **Keyboard-attached collapsed bottom toolbar**: When the software keyboard or
  Find Navigator opens with bottom omnibox enabled, Bling collapses the bottom
  toolbar into a compact location indicator above the keyboard with an outer
  hairline separator (`setLocationIndicatorVisible:forNotification:`).
- **IPH highlights & notification blue dots**: `ToolbarButton` and
  `LegacyToolbarButton` support blue IPH highlight states (`iphHighlighted`) and
  `6pt` top-right blue notification dots (`hasBlueDot`) on the Tools Menu and
  Tab Grid buttons; unmodeled in Figma.
- **Tab Group state on Tab Grid button**: Both `ToolbarTabGridBadgeButton` and
  `ToolbarTabGridButton` swap from a single rounded square to a stacked-squares
  symbol (`SymbolSquareFilledOnSquare` / `SymbolTabs`) with offset count label
  when browsing inside a Tab Group; Figma only models the normal single-square
  icon.
- **Gemini / Assistant toolbar button & iPhone Duo vertical sidebar**: Next IA
  adds an iPad `_assistantButton` (with animated circular
  `showsActiveHighlight`) and `VerticalSidebarViewController` for folded iPhone
  Duo layouts; neither is modeled in Figma.
- **Tab Switcher selection mode & floating iPad/landscape FAB**:
  `Type=Tab Switcher` models a generic 3-slot bottom bar (`Button` / `+` /
  `Button`), missing the selection-mode toolbar (`Close Tabs` / Share icon /
  `Add To`) and the floating bottom-trailing `TabGridNewTabButton`
  (`44pt`/`52pt`) used on iPad and iPhone landscape.
- **Long-press context menus (`UIMenu`) & pressed/hover states**: Back, Forward,
  New Tab, and Tab Grid buttons support long-press `UIMenu` triggers and iPadOS
  pointer hover styles; browser toolbar button pressed/highlighted states are
  not modeled in Figma.

### 2. Token hygiene bugs, inconsistencies, and naming drift in Figma

- **Raw hex `#FF6D6B` in `.base.toolbar-buttons`**: Both `Variant=Destructive`
  variants (`21032:35711`, `21032:35713`) hardcode raw hex `#FF6D6B` instead of
  binding a semantic destructive token, whereas `.base.toolbar-action-item`
  `Variant=Destructive` binds `bling/sys/background/iOS-system/red` (`#FF4245`),
  and Bling uses `kRed600Color` (`#D93025` light / `#F28B82` dark).
- **Static reference blues instead of semantic Chrome blue**:
  `.base.toolbar-icon-button` (`Primary` / `Primary Squared`) binds
  `bling/ref/color/static/blue/350` (`#60ABFF`) instead of Chrome's
  `kStaticBlue400Color` (`#669DF6`), and `.base.toolbar-badge` binds
  `bling/sys/background/iOS-system/blue` (`#0088FF`) instead of `kBlue600Color`
  (`#1A73E8`).
- **Inconsistent icon tint & font weight across `Toolbar` variants**:
  - `Type=Bottom` applies `opacity: 0.8` to enabled Back, Tab Grid, and Ellipsis
    icons (whereas `Type=iPad` renders the same `bling/sys/action/level-6` icons
    at 100% opacity, and Bling uses 100% opacity everywhere).
  - `Type=Bottom` `square.number` uses `SF Pro Rounded Semibold 12px`, while
    `Type=iPad` `square.number` uses `SF Pro Rounded Bold 12px` (and Bling uses
    `Bold` or `Heavy` at `11pt`/`13pt` with `-0.8` kerning).
  - In `Type=Tab Switcher`, the `.base.toolbar-icon-button` instance overrides
    the `+` icon color from `bling/sys/vibrant-controls/tertiary` (`#262626`) to
    `bling/ref/color/static/grey/black` (`#000000`).
- **Legacy font family & color mismatch on `TG Indicator`**: `Type=Top` binds
  `bling/font/font-family/tab` (`SF Pro Text:Medium` `14px`) in
  `bling/sys/text/primary-low` (`#5F6367`), whereas `TabGroupIndicatorView` uses
  standard `UIFontTextStyleSubheadline` (`15pt` Regular) in `kTextPrimaryColor`
  (`#000000` light / `#FFFFFF` dark).
- **Unread badge seal mismatch**: `.base.toolbar-badge` (`seal=true`) shows a
  `16px` blue `seal.fill` starburst with a white `"N"` letter; Bling's
  `LocationBarBadgeViewController` renders a plain `6pt` blue circle
  (`_unreadIndicatorView`).
- **Layer naming typo & showcase/status drift**: `Type=Top` (`2860:22044`) and
  `Type=Bottom` (`2860:22125`) misspell the omnibox row as `"Ombinox + button"`.
  `Type=Tab Switcher` (`21032:104593`) exists in the Admin Core component set
  but is omitted from the `Core-components/Toolbar` showcase (`2860:29352`),
  whose header still reads `PRODUCTION STATUS: FULLY LAUNCHED` while Admin Core
  reads `PRODUCTION STATUS: IOS26`.

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- **Prioritize high-frequency browser actions and limit clutter**: Use the
  toolbar to provide immediate, predictable access to core browsing tasks—back
  and forward navigation, reloading or stopping a page load, accessing the
  address bar, switching tabs, sharing, and opening the overflow menu. Keep the
  action set compact so controls remain legible and evenly spaced without
  crowding the address bar.
- **Adapt layout cleanly across device sizes and orientations**: On compact
  iPhone screens, keep the address bar unobstructed and respect user choice
  between top and bottom placement; on iPad and wide layouts, consolidate
  navigation controls, the centered address bar, and trailing tools into a
  single top bar. Never manually draw system status bars or home indicators as
  part of toolbar layouts—always anchor to safe areas.
- **Collapse gracefully during scrolling and text entry**: Transition smoothly
  into a compact fullscreen state on scroll to maximize web content area,
  retaining only the condensed host origin (plus incognito or security context
  when relevant) and allowing a single tap on the collapsed bar to expand the
  full toolbar. When the bottom address bar is active and the software keyboard
  appears for web input, dock a compact location indicator cleanly above the
  keyboard.
- **Distinguish Incognito and Tab Group context clearly**: Use the dark
  Incognito toolbar surface and badge cues so private browsing state is
  unmistakable even in fullscreen mode. When browsing inside a Tab Group on
  compact devices, surface the Tab Group indicator strip directly adjacent to
  the top toolbar and reflect group membership on the Tab Switcher button.
- **Use transient badges sparingly inside the address bar**: Present contextual
  toolbar badges (such as Reader Mode availability) as a brief expanded pill
  that collapses cleanly to an icon-only capsule, and allow users to swipe or
  tap to dismiss without obscuring the page origin.
- **Follow native action hierarchy in the Tab Switcher toolbar**: Keep the
  primary creation action visually distinct in the center (or floating corner on
  wide screens), place dismissal (`Done`) at the trailing edge, and present
  multi-step or destructive bulk actions (such as closing tabs or adding to a
  group) through native contextual menus with clear destructive styling.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **Reuse the shared toolbar architecture**: Use `ToolbarViewController` (the
  default Next IA toolbar via `MainToolbarCoordinator`) rather than building
  ad-hoc browser chrome views. Register toolbar views and buttons with
  `LayoutGuideCenter` (`kPrimaryToolbarGuide`, `kSecondaryToolbarGuide`,
  `kTopOmniboxGuide`, `kToolsMenuGuide`, `kTabSwitcherGuide`,
  `kBackButtonGuide`, `kForwardButtonGuide`, `kShareButtonGuide`) so popups, IPH
  bubbles, and transitions anchor accurately across rotations and
  `VerticalSidebarViewController` handoffs.
- **VoiceOver labels, hints, and dynamic values**: Every icon-only toolbar
  button must provide a localized `accessibilityLabel`, a stable
  `accessibilityIdentifier` (e.g., `kToolbarBackButtonIdentifier`,
  `kToolbarToolsMenuButtonIdentifier`), and—where long-press menus exist—an
  `accessibilityHint` (`IDS_IOS_TOOLBAR_ACCESSIBILITY_HINT_BACK`,
  `IDS_IOS_TOOLBAR_ACCESSIBILITY_HINT_TAB_GRID`). Update `accessibilityValue`
  dynamically for tab counts (`ToolbarTabGridBadgeButton` /
  `ToolbarTabGridButton`), page load progress (`ToolbarProgressBar`), and unread
  blue dots (`blueDotAccessibilityLabel`). Ensure the collapsed fullscreen bar
  exposes `collapsedToolbarButton` with
  `IDS_IOS_COLLAPSED_PRIMARY_TOOLBAR_BUTTON` /
  `IDS_IOS_COLLAPSED_SECONDARY_TOOLBAR_BUTTON` so VoiceOver users can exit
  fullscreen.
- **Dynamic Type & Display Accommodations**: Allow toolbar URL labels, Tab Group
  indicators, and contextual badges to scale with Dynamic Type (`UIFontMetrics`
  / `adjustsFontForContentSizeCategory = YES`, clamping only where required to
  prevent clipping such as `UIContentSizeCategoryAccessibilityLarge` in
  `LocationBarBadgeViewController` and `AccessibilityExtraLarge` in
  `ToolbarClampedFontSizeMultiplier`). Respect
  `UIAccessibilityIsBoldTextEnabled()` in `TextForTabCount`, and rely on UIKit
  `UIGlassEffect` / `UIButtonConfiguration.glassButtonConfiguration` on iOS 26+
  so **Reduce Transparency** and **Increase Contrast** adapt automatically.
- **Hardware keyboard & iPadOS pointer support**: Support hardware keyboard
  shortcuts (`UIKeyCommand.cr_close` in `PrimaryToolbarViewController` and
  `TabGridBottomToolbar`; `UIKeyCommand.cr_closeAll` in `TabGridBottomToolbar`),
  enable `pointerInteractionEnabled = YES` with rounded-rect / circle lift
  pointer styles (`pointerStyleProvider`), and attach a
  `UIHoverGestureRecognizer` on `collapsedToolbarButton` so hovering the pointer
  at the top edge exits fullscreen on iPadOS.
- **Touch targets**: Maintain at least `44×44pt` effective hit targets for
  primary toolbar actions (`kAdaptiveToolbarButtonWidth`/`Height` in legacy;
  `kButtonHeight = 44pt` / `kButtonMinWidth = 44pt` in `TabGridBottomToolbar`).
  Where visual button chrome is `38×38pt` (`ToolbarButton`,
  `TabGridNewTabButton`), ensure generous spacing or extended hit regions so
  adjacent controls are easy to tap accurately.

### 3. Icon Usage Guidelines

- **Use monochrome template SF Symbols with consistent sizing**: Load toolbar
  icons via `SymbolWithPointSize` / `SymbolWithConfiguration` in template
  rendering mode so tint colors adapt cleanly across light, dark, Incognito,
  disabled (`40%` alpha in `ToolbarButton`), and IPH highlight states. Match the
  active toolbar tier (`23pt` in 5-button Next IA, `24pt` in legacy /
  `kNextOldDesign`, `19pt` in compact Next IA, `15pt` for `LocationBarBadge`,
  and `24pt`/`28pt`/`34pt` in `TabGridNewTabButton`).
- **Mirror directional icons in RTL and balance optical alignment**: Flip
  directional navigation symbols (`SymbolBack`, `SymbolForward`) for
  right-to-left locales (`imageFlippedForRightToLeftLayoutDirection`), and
  preserve the bottom optical padding offset on the system Share icon
  (`SymbolShare`) so its upward arrow visually aligns with neighboring toolbar
  glyphs.
- **Follow Chrome's Tab Grid badge conventions**: Render the tab count inside
  `SymbolSquareNumber` / `SymbolApp` (or `SymbolSquareFilledOnSquare` /
  `SymbolTabs` with offset label when inside a Tab Group) using rounded numeric
  typography (`TextForTabCount`), displaying `":)"` when more than 99 tabs are
  open while keeping the exact numeric count in `accessibilityValue`.
