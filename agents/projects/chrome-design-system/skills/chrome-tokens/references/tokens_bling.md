# Chrome Design System Token Mappings — Bling (Figma to iOS)

This document maps all 935 Bling Figma design tokens cataloged in
[figma-variables-bling.md](./figma-variables-bling.md) to their equivalent
Chromium iOS semantic color names
(`ios/chrome/common/ui/colors/semantic_color_names.h`), SwiftUI `Color`
extensions (`Color+Chrome.swift`), UIKit dynamic colors/text styles/materials,
and shared layout constants.

- **Light Value** and **Dark Value** are the `Light` and `Dark` modes of the
  Figma `System colors` collection, with aliases resolved. A dash (`—`) means
  the token has no color modes in Figma.
- Chromium iOS colorsets in
  `ios/chrome/common/ui/colors/resources/Assets.xcassets/` use Display P3 color
  space and are loaded via `[UIColor colorNamed:k...Color]` (Objective-C) or
  `Color.<name>` (SwiftUI). Some colors differ slightly from Figma sRGB values
  or iOS 26 Liquid Glass tint treatments.
- Figma naming quirks (such as `Title/Titile Large (Regular)` and
  `bling/elevation/+ 15`..`+ 20`) are preserved verbatim to match Figma Dev
  Mode.
- **(none)** means no canonical equivalent identifier was found in Chromium iOS
  or UIKit.

## Table of Contents

- [1. System Colors](#1_system-colors) (`222` entries)
  - [bling/sys/action](#bling_sys_action) (`16`)
  - [bling/sys/background/color](#bling_sys_background_color) (`29`)
  - [bling/sys/background/default](#bling_sys_background_default) (`14`)
  - [bling/sys/background/fade](#bling_sys_background_fade) (`21`)
  - [bling/sys/background/grouped](#bling_sys_background_grouped) (`9`)
  - [bling/sys/background/iOS-system](#bling_sys_background_ios_system) (`8`)
  - [bling/sys/background/state](#bling_sys_background_state) (`5`)
  - [bling/sys/fills](#bling_sys_fills) (`4`)
  - [bling/sys/fills_vibrant](#bling_sys_fills_vibrant) (`5`)
  - [bling/sys/material string](#bling_sys_material-string) (`1`)
  - [bling/sys/outline](#bling_sys_outline) (`6`)
  - [bling/sys/overlays](#bling_sys_overlays) (`2`)
  - [bling/sys/state](#bling_sys_state) (`2`)
  - [bling/sys/text](#bling_sys_text) (`13`)
  - [bling/sys/vibrant](#bling_sys_vibrant) (`4`)
  - [bling/sys/vibrant-controls](#bling_sys_vibrant_controls) (`4`)
  - [bling/macro/FAB](#bling_macro_fab) (`7`)
  - [bling/macro/IPH](#bling_macro_iph) (`1`)
  - [bling/macro/NTP](#bling_macro_ntp) (`4`)
  - [bling/macro/buttons](#bling_macro_buttons) (`8`)
  - [bling/macro/buttons-small](#bling_macro_buttons_small) (`5`)
  - [bling/macro/list-item](#bling_macro_list_item) (`1`)
  - [bling/macro/magic-stack](#bling_macro_magic_stack) (`2`)
  - [bling/macro/message](#bling_macro_message) (`1`)
  - [bling/macro/navigation-bar](#bling_macro_navigation_bar) (`2`)
  - [bling/macro/sheets](#bling_macro_sheets) (`1`)
  - [bling/macro/tab](#bling_macro_tab) (`32`)
  - [bling/macro/tab-strip](#bling_macro_tab_strip) (`12`)
  - [bling/macro/widget](#bling_macro_widget) (`3`)
- [2. Reference Colors and Elevation](#2_reference-colors-and-elevation) (`303`
  entries)
  - [bling/ref/color/TG](#bling_ref_color_tg) (`18`)
  - [bling/ref/color/fills](#bling_ref_color_fills) (`18`)
  - [bling/ref/color/iOS](#bling_ref_color_ios) (`77`)
  - [bling/ref/color/labels](#bling_ref_color_labels) (`9`)
  - [bling/ref/color/materials](#bling_ref_color_materials) (`50`)
  - [bling/ref/color/miscellaneous](#bling_ref_color_miscellaneous) (`3`)
  - [bling/ref/color/static](#bling_ref_color_static) (`110`)
  - [bling/ref/elevation](#bling_ref_elevation) (`18`)
- [3. Bling Typography](#3_bling-typography) (`86` entries)
  - [bling/font/font-family](#bling_font_font_family) (`3`)
  - [bling/font/font-size](#bling_font_font_size) (`25`)
  - [bling/font/font-weight](#bling_font_font_weight) (`6`)
  - [bling/font/letter-spacing](#bling_font_letter_spacing) (`27`)
  - [bling/font/line-height](#bling_font_line_height) (`25`)
- [4. Shape](#4_shape) (`66` entries)
  - [bling/shape/corner-radius](#bling_shape_corner_radius) (`25`)
  - [bling/shape/spacing](#bling_shape_spacing) (`41`)
- [5. Elevation](#5_elevation) (`135` entries)
  - [bling/elevation/+1](#bling_elevation_1) (`10`)
  - [bling/elevation/+2](#bling_elevation_2) (`10`)
  - [bling/elevation/+3](#bling_elevation_3) (`10`)
  - [bling/elevation/+4](#bling_elevation_4) (`10`)
  - [bling/elevation/+5](#bling_elevation_5) (`10`)
  - [bling/elevation/+6](#bling_elevation_6) (`10`)
  - [bling/elevation/+7](#bling_elevation_7) (`5`)
  - [bling/elevation/+8](#bling_elevation_8) (`5`)
  - [bling/elevation/+9](#bling_elevation_9) (`5`)
  - [bling/elevation/+10](#bling_elevation_10) (`5`)
  - [bling/elevation/+11](#bling_elevation_11) (`5`)
  - [bling/elevation/+13](#bling_elevation_13) (`5`)
  - [bling/elevation/+14](#bling_elevation_14) (`5`)
  - [bling/elevation/+ 15](#bling_elevation_15) (`5`)
  - [bling/elevation/+ 16](#bling_elevation_16) (`5`)
  - [bling/elevation/+ 17](#bling_elevation_17) (`5`)
  - [bling/elevation/+ 18](#bling_elevation_18) (`5`)
  - [bling/elevation/+ 19](#bling_elevation_19) (`5`)
  - [bling/elevation/+ 20](#bling_elevation_20) (`5`)
  - [bling/elevation/Icon shadow](#bling_elevation_icon-shadow) (`5`)
  - [bling/elevation/Keyboard bar](#bling_elevation_keyboard-bar) (`5`)
- [6. Styles](#6_styles) (`123` entries)
  - [Text Styles](#text-styles) (`47`)
  - [Effect Styles](#effect-styles) (`31`)
  - [Paint Styles](#paint-styles) (`45`)
- [Token Resolution Pipelines](#token-resolution-pipelines)

______________________________________________________________________

## 1. System Colors

Variables from the `System colors` collection (`222` variables: `144`
`bling/sys/*` and `78` `bling/macro/*`).

### bling/sys/action

| Figma Variable Name                        | Light Value | Dark Value | Bling (iOS) Equivalent                              |
| :----------------------------------------- | :---------- | :--------- | :-------------------------------------------------- |
| `bling/sys/action/Inverse-link`            | `#8ab4f8`   | `#1a73e8`  | **(none)**                                          |
| `bling/sys/action/delete`                  | `#d93025`   | `#f28b82`  | `kRedColor` / `kRed600Color`                        |
| `bling/sys/action/level-5`                 | `#9aa0a6`   | `#80868b`  | **(none)**                                          |
| `bling/sys/action/level-6`                 | `#80868b`   | `#e8eaed`  | **(none)**                                          |
| `bling/sys/action/link`                    | `#1a73e8`   | `#8ab4f8`  | `kBlueColor` / `Color.chromeBlue`                   |
| `bling/sys/action/price`                   | `#137333`   | `#ceead6`  | `kGreen800Color`                                    |
| `bling/sys/action/primary`                 | `#ffffff`   | `#000000`  | `kSolidWhiteColor` / `kSolidButtonTextColor`        |
| `bling/sys/action/primary-high-inverse`    | `#000000`   | `#ffffff`  | `kSolidBlackColor`                                  |
| `bling/sys/action/primary-inverse`         | `#5f6367`   | `#bdc1c6`  | `kCloseButtonColor`                                 |
| `bling/sys/action/quaternary`              | `#bdc1c6`   | `#3c4043`  | **(none)**                                          |
| `bling/sys/action/quaternary-2`            | `#d9dce1`   | `#202124`  | **(none)**                                          |
| `bling/sys/action/quaternary-low-emphasis` | `#e8eaed`   | `#5f6367`  | **(none)**                                          |
| `bling/sys/action/secondary`               | `#1a73e8`   | `#8ab4f8`  | `kBlueColor` / `Color.chromeBlue` / `kBlue600Color` |
| `bling/sys/action/secondary-variant`       | `#0077f7`   | `#8ab4f8`  | **(none)**                                          |
| `bling/sys/action/tertiary`                | `#1a73e8`   | `#000000`  | **(none)**                                          |
| `bling/sys/action/white`                   | `#ffffff`   | `#ffffff`  | `UIColor.whiteColor`                                |

### bling/sys/background/color

| Figma Variable Name                     | Light Value | Dark Value | Bling (iOS) Equivalent                              |
| :-------------------------------------- | :---------- | :--------- | :-------------------------------------------------- |
| `bling/sys/background/color/blue/200`   | `#aecbfa`   | `#1967d2`  | **(none)**                                          |
| `bling/sys/background/color/blue/300`   | `#8ab4f8`   | `#1a73e8`  | `kBlue300Color`                                     |
| `bling/sys/background/color/blue/400`   | `#669df6`   | `#4285f4`  | `kBlue400Color`                                     |
| `bling/sys/background/color/blue/50`    | `#e8f0fe`   | `#8ab4f8`  | `kBlueHaloColor` / `Color.blueHalo`                 |
| `bling/sys/background/color/blue/500`   | `#4285f4`   | `#669df6`  | `kBlue500Color` / `Color.blue500`                   |
| `bling/sys/background/color/blue/600`   | `#1a73e8`   | `#8ab4f8`  | `kBlueColor` / `Color.chromeBlue` / `kBlue600Color` |
| `bling/sys/background/color/blue/700`   | `#1967d2`   | `#aecbfa`  | `kBlue700Color`                                     |
| `bling/sys/background/color/blue/800`   | `#185abc`   | `#d2e3fc`  | **(none)**                                          |
| `bling/sys/background/color/blue/900`   | `#174ea6`   | `#e8f0fe`  | `kBlue900Color`                                     |
| `bling/sys/background/color/green/100`  | `#ceead6`   | `#137333`  | `kGreen100Color`                                    |
| `bling/sys/background/color/green/200`  | `#a8dab5`   | `#188038`  | **(none)**                                          |
| `bling/sys/background/color/green/300`  | `#81c995`   | `#1e8e3e`  | `kGreen300Color`                                    |
| `bling/sys/background/color/green/400`  | `#5bb974`   | `#34a853`  | `kGreen400Color`                                    |
| `bling/sys/background/color/green/50`   | `#e6f4ea`   | `#0d652d`  | **(none)**                                          |
| `bling/sys/background/color/green/500`  | `#34a853`   | `#5bb974`  | `kGreen500Color`                                    |
| `bling/sys/background/color/green/600`  | `#1e8e3e`   | `#81c995`  | `kGreen600Color`                                    |
| `bling/sys/background/color/green/700`  | `#188038`   | `#a8dab5`  | `kGreen700Color`                                    |
| `bling/sys/background/color/green/800`  | `#137333`   | `#ceead6`  | `kGreen800Color`                                    |
| `bling/sys/background/color/green/900`  | `#0d652d`   | `#e6f4ea`  | **(none)**                                          |
| `bling/sys/background/color/grey/100`   | `#f2f2f6`   | `#1c1c1e`  | **(none)**                                          |
| `bling/sys/background/color/grey/300`   | `#e5e5ea`   | `#2c2c2e`  | **(none)**                                          |
| `bling/sys/background/color/grey/400`   | `#c7c7cc`   | `#48484a`  | **(none)**                                          |
| `bling/sys/background/color/grey/450`   | `#bdc1c6`   | `#9aa0a6`  | `kGrey400Color`                                     |
| `bling/sys/background/color/grey/500`   | `#9aa0a6`   | `#bdc1c6`  | `kGrey500Color` / `Color.grey500`                   |
| `bling/sys/background/color/orange/500` | `#fa7b17`   | `#fa903e`  | `kOrange500Color`                                   |
| `bling/sys/background/color/pink/500`   | `#f439a0`   | `#ff63b8`  | `kPink500Color`                                     |
| `bling/sys/background/color/purple/500` | `#a142f4`   | `#af5cf7`  | `kPurple500Color`                                   |
| `bling/sys/background/color/red/500`    | `#ea4335`   | `#ee675c`  | `kRed500Color` / `Color.red500`                     |
| `bling/sys/background/color/yellow/500` | `#fbbc04`   | `#fcc934`  | `kYellow500Color`                                   |

### bling/sys/background/default

| Figma Variable Name                              | Light Value | Dark Value  | Bling (iOS) Equivalent                                                                               |
| :----------------------------------------------- | :---------- | :---------- | :--------------------------------------------------------------------------------------------------- |
| `bling/sys/background/default/Illustration`      | `#e8e9ed`   | `#000000`   | **(none)**                                                                                           |
| `bling/sys/background/default/level-5`           | `#d1d5db`   | `#202020eb` | **(none)**                                                                                           |
| `bling/sys/background/default/level-6`           | `#f1f3f4`   | `#464a4e`   | `kGrey100Color`                                                                                      |
| `bling/sys/background/default/level-7`           | `#d9dce1`   | `#202124`   | **(none)**                                                                                           |
| `bling/sys/background/default/opacity`           | `#7878801f` | `#7676803d` | **(none)**                                                                                           |
| `bling/sys/background/default/primary`           | `#ffffff`   | `#202124`   | `kPrimaryBackgroundColor` / `Color.primaryBackground` / `UIColor.systemBackgroundColor`              |
| `bling/sys/background/default/primary-emphasis`  | `#f8f9fa`   | `#3c4043`   | `kGrey50Color`                                                                                       |
| `bling/sys/background/default/primary-inverse`   | `#202124`   | `#ffffff`   | `kInvertedPrimaryBackgroundColor`                                                                    |
| `bling/sys/background/default/quaternary`        | `#dde0e1`   | `#38393c`   | **(none)**                                                                                           |
| `bling/sys/background/default/secondary`         | `#f1f3f4`   | `#363739`   | `kSecondaryBackgroundColor` / `Color.secondaryBackground` / `UIColor.secondarySystemBackgroundColor` |
| `bling/sys/background/default/secondary-blurred` | `#fafafaf2` | `#202124f2` | **(none)**                                                                                           |
| `bling/sys/background/default/secondary-inverse` | `#363739`   | `#f1f3f4`   | **(none)**                                                                                           |
| `bling/sys/background/default/tertiary`          | `#d9dce1`   | `#464a4e`   | `kTertiaryBackgroundColor` / `UIColor.tertiarySystemBackgroundColor`                                 |
| `bling/sys/background/default/tertiary-inverse`  | `#5f6367`   | `#bdc1c6`   | **(none)**                                                                                           |

### bling/sys/background/fade

| Figma Variable Name                                 | Light Value | Dark Value  | Bling (iOS) Equivalent |
| :-------------------------------------------------- | :---------- | :---------- | :--------------------- |
| `bling/sys/background/fade/angular-end`             | `#6a717d00` | `#8e8e9300` | **(none)**             |
| `bling/sys/background/fade/angular-start`           | `#60606799` | `#ebebf599` | **(none)**             |
| `bling/sys/background/fade/fade-1-end`              | `#ffffff`   | `#000000`   | **(none)**             |
| `bling/sys/background/fade/fade-1-end-inverse`      | `#000000`   | `#ffffff`   | **(none)**             |
| `bling/sys/background/fade/fade-1-start`            | `#ffffff00` | `#00000000` | **(none)**             |
| `bling/sys/background/fade/fade-1-start-inverse`    | `#00000000` | `#ffffff00` | **(none)**             |
| `bling/sys/background/fade/fade-2`                  | `#00000033` | `#ffffff33` | **(none)**             |
| `bling/sys/background/fade/fade-level-6-grouped`    | `#dadce000` | `#20212400` | **(none)**             |
| `bling/sys/background/fade/fade-level-7`            | `#dadce000` | `#20212400` | **(none)**             |
| `bling/sys/background/fade/fade-primary`            | `#ffffff00` | `#20212400` | **(none)**             |
| `bling/sys/background/fade/fade-primary-grouped`    | `#f1f3f400` | `#20212400` | **(none)**             |
| `bling/sys/background/fade/fade-secondary`          | `#f1f3f400` | `#5f636800` | **(none)**             |
| `bling/sys/background/fade/fade-secondary-grouped`  | `#ffffff00` | `#35373900` | **(none)**             |
| `bling/sys/background/fade/fade-tertiary`           | `#dadce000` | `#464a4e00` | **(none)**             |
| `bling/sys/background/fade/fade-tertiary-grouped`   | `#f1f3f400` | `#5f636800` | **(none)**             |
| `bling/sys/background/fade/keyboard-bar-fade`       | `#f1f3f4b2` | `#353739f2` | **(none)**             |
| `bling/sys/background/fade/keyboard-fade`           | `#1e212c1f` | `#0000006b` | **(none)**             |
| `bling/sys/background/fade/omnibox-fade-end`        | `#51679429` | `#5f6367`   | **(none)**             |
| `bling/sys/background/fade/omnibox-fade-start`      | `#15367929` | `#5f6367`   | **(none)**             |
| `bling/sys/background/fade/search-tint`             | `#ffffff99` | `#00000000` | **(none)**             |
| `bling/sys/background/fade/tabstrip-incognito-fade` | `#35373900` | `#35373900` | **(none)**             |

### bling/sys/background/grouped

| Figma Variable Name                             | Light Value | Dark Value | Bling (iOS) Equivalent                                                                                                    |
| :---------------------------------------------- | :---------- | :--------- | :------------------------------------------------------------------------------------------------------------------------ |
| `bling/sys/background/grouped/level-5`          | `#d9dce1`   | `#000000`  | **(none)**                                                                                                                |
| `bling/sys/background/grouped/level-6`          | `#d9dce1`   | `#202124`  | **(none)**                                                                                                                |
| `bling/sys/background/grouped/level-7`          | `#e8eaed`   | `#000000`  | **(none)**                                                                                                                |
| `bling/sys/background/grouped/level-8`          | `#c7c7c7`   | `#000000`  | **(none)**                                                                                                                |
| `bling/sys/background/grouped/primary`          | `#f1f3f4`   | `#202124`  | `kGroupedPrimaryBackgroundColor` / `Color.groupedPrimaryBackground` / `UIColor.systemGroupedBackgroundColor`              |
| `bling/sys/background/grouped/primary-elevated` | `#ffffff`   | `#1c1c1e`  | **(none)**                                                                                                                |
| `bling/sys/background/grouped/quaternary`       | `#ffffff`   | `#5f6367`  | **(none)**                                                                                                                |
| `bling/sys/background/grouped/secondary`        | `#ffffff`   | `#33373a`  | `kGroupedSecondaryBackgroundColor` / `Color.groupedSecondaryBackground` / `UIColor.secondarySystemGroupedBackgroundColor` |
| `bling/sys/background/grouped/tertiary`         | `#e8eaed`   | `#5f6367`  | `UIColor.tertiarySystemGroupedBackgroundColor`                                                                            |

### bling/sys/background/iOS-system

| Figma Variable Name                      | Light Value | Dark Value | Bling (iOS) Equivalent      |
| :--------------------------------------- | :---------- | :--------- | :-------------------------- |
| `bling/sys/background/iOS-system/blue`   | `#0088ff`   | `#0091ff`  | `UIColor.systemBlueColor`   |
| `bling/sys/background/iOS-system/blue-2` | `#0088ff`   | `#7db5ff`  | **(none)**                  |
| `bling/sys/background/iOS-system/blue-3` | `#0077f7`   | `#7db5ff`  | **(none)**                  |
| `bling/sys/background/iOS-system/green`  | `#34c759`   | `#30d158`  | `UIColor.systemGreenColor`  |
| `bling/sys/background/iOS-system/orange` | `#ff9500`   | `#ff9f0a`  | `UIColor.systemOrangeColor` |
| `bling/sys/background/iOS-system/red`    | `#ff383c`   | `#ff4245`  | `UIColor.systemRedColor`    |
| `bling/sys/background/iOS-system/red-2`  | `#ff0000`   | `#ff7a78`  | **(none)**                  |
| `bling/sys/background/iOS-system/yellow` | `#ffcc00`   | `#ffd60a`  | `UIColor.systemYellowColor` |

### bling/sys/background/state

| Figma Variable Name                             | Light Value | Dark Value  | Bling (iOS) Equivalent                                        |
| :---------------------------------------------- | :---------- | :---------- | :------------------------------------------------------------ |
| `bling/sys/background/state/disabled`           | `#e8eaed`   | `#3c4043`   | `kGrey200Color` / `Color.grey200`                             |
| `bling/sys/background/state/disabled-container` | `#1f1f1f1f` | `#e3e3e31f` | **(none)**                                                    |
| `bling/sys/background/state/grouped-selected`   | `#d9e6f4`   | `#3c444d`   | **(none)**                                                    |
| `bling/sys/background/state/on-disabled`        | `#1f1f1f61` | `#e3e3e361` | **(none)**                                                    |
| `bling/sys/background/state/selected`           | `#f2f6ff`   | `#3c4043`   | `kTableViewRowHighlightColor` / `Color.tableRowViewHighlight` |

### bling/sys/fills

| Figma Variable Name          | Light Value | Dark Value  | Bling (iOS) Equivalent              |
| :--------------------------- | :---------- | :---------- | :---------------------------------- |
| `bling/sys/fills/primary`    | `#78787833` | `#7878805c` | `UIColor.systemFillColor`           |
| `bling/sys/fills/quaternary` | `#74748014` | `#7676802e` | `UIColor.quaternarySystemFillColor` |
| `bling/sys/fills/secondary`  | `#78788029` | `#78788052` | `UIColor.secondarySystemFillColor`  |
| `bling/sys/fills/tertiary`   | `#7676801f` | `#7676803d` | `UIColor.tertiarySystemFillColor`   |

### bling/sys/fills_vibrant

| Figma Variable Name                  | Light Value | Dark Value | Bling (iOS) Equivalent |
| :----------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/sys/fills_vibrant/primary`    | `#cccccc`   | `#333333`  | **(none)**             |
| `bling/sys/fills_vibrant/quaternary` | `#ececec`   | `#49494b`  | **(none)**             |
| `bling/sys/fills_vibrant/secondary`  | `#e0e0e0`   | `#1f1f1f`  | **(none)**             |
| `bling/sys/fills_vibrant/switch`     | `#c5c5c7`   | `#6b6c70`  | **(none)**             |
| `bling/sys/fills_vibrant/tertiary`   | `#ececec`   | `#121212`  | **(none)**             |

### bling/sys/material string

| Figma Variable Name              | Light Value | Dark Value | Bling (iOS) Equivalent |
| :------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/sys/material string/mode` | `Light`     | `Dark`     | **(none)**             |

### bling/sys/outline

| Figma Variable Name                         | Light Value | Dark Value  | Bling (iOS) Equivalent                                           |
| :------------------------------------------ | :---------- | :---------- | :--------------------------------------------------------------- |
| `bling/sys/outline/card-separator`          | `#9aa0a6`   | `#3a3b3d`   | `kSeparatorColor` / `Color.separator` / `UIColor.separatorColor` |
| `bling/sys/outline/large-separator`         | `#00000014` | `#00000014` | **(none)**                                                       |
| `bling/sys/outline/outline-active-pin-pad`  | `#0b57d0`   | `#8ab4f8`   | **(none)**                                                       |
| `bling/sys/outline/outline-default-pin-pad` | `#c7c7c7`   | `#f1f3f4`   | **(none)**                                                       |
| `bling/sys/outline/separator-vibrant`       | `#e6e6e6`   | `#1a1a1a`   | `UIColor.separatorColor`                                         |
| `bling/sys/outline/small-separator`         | `#8080808c` | `#8080808c` | `kSeparatorColor` / `Color.separator` / `UIColor.separatorColor` |

### bling/sys/overlays

| Figma Variable Name               | Light Value | Dark Value  | Bling (iOS) Equivalent        |
| :-------------------------------- | :---------- | :---------- | :---------------------------- |
| `bling/sys/overlays/scrim`        | `#00000033` | `#00000033` | `kScrimBackgroundColor`       |
| `bling/sys/overlays/scrim-alerts` | `#29293a3b` | `#1212128f` | `kDarkerScrimBackgroundColor` |

### bling/sys/state

| Figma Variable Name        | Light Value | Dark Value | Bling (iOS) Equivalent |
| :------------------------- | :---------- | :--------- | :--------------------- |
| `bling/sys/state/disabled` | `#9aa0a6`   | `#80868b`  | `kDisabledTintColor`   |
| `bling/sys/state/inactive` | `#80868b`   | `#d9dce1`  | `kGrey600Color`        |

### bling/sys/text

| Figma Variable Name                | Light Value | Dark Value  | Bling (iOS) Equivalent                                                           |
| :--------------------------------- | :---------- | :---------- | :------------------------------------------------------------------------------- |
| `bling/sys/text/error`             | `#c5221f`   | `#f28b82`   | `kRedColor`                                                                      |
| `bling/sys/text/level-5`           | `#3a3b3d`   | `#ffffff`   | **(none)**                                                                       |
| `bling/sys/text/level-6`           | `#0d0d0f96` | `#ffffff`   | **(none)**                                                                       |
| `bling/sys/text/level-7`           | `#ffffff`   | `#3c4043`   | **(none)**                                                                       |
| `bling/sys/text/level-8`           | `#7c7e82`   | `#c7c7c7`   | **(none)**                                                                       |
| `bling/sys/text/primary`           | `#000000`   | `#ffffff`   | `kTextPrimaryColor` / `Color.textPrimary` / `UIColor.labelColor`                 |
| `bling/sys/text/primary-inverse`   | `#ffffff`   | `#000000`   | `kInvertedTextPrimaryColor`                                                      |
| `bling/sys/text/primary-low`       | `#5f6367`   | `#d9dce1`   | **(none)**                                                                       |
| `bling/sys/text/quaternary`        | `#3c3c433d` | `#83838e99` | `kTextQuaternaryColor` / `Color.textQuaternary` / `UIColor.quaternaryLabelColor` |
| `bling/sys/text/secondary`         | `#0d0d0fa8` | `#ebebf599` | `kTextSecondaryColor` / `Color.textSecondary` / `UIColor.secondaryLabelColor`    |
| `bling/sys/text/secondary-inverse` | `#ebebf599` | `#0d0d0fa8` | `kInvertedTextSecondaryColor`                                                    |
| `bling/sys/text/tertiary`          | `#3c3c4399` | `#ebebf54d` | `kTextTertiaryColor` / `Color.textTertiary` / `UIColor.tertiaryLabelColor`       |
| `bling/sys/text/white`             | `#ffffff`   | `#ffffff`   | `UIColor.whiteColor`                                                             |

### bling/sys/vibrant

| Figma Variable Name            | Light Value | Dark Value | Bling (iOS) Equivalent |
| :----------------------------- | :---------- | :--------- | :--------------------- |
| `bling/sys/vibrant/primary`    | `#333333`   | `#ffffff`  | **(none)**             |
| `bling/sys/vibrant/quaternary` | `#d9d9d9`   | `#262626`  | **(none)**             |
| `bling/sys/vibrant/secondary`  | `#999999`   | `#999999`  | **(none)**             |
| `bling/sys/vibrant/tertiary`   | `#bfbfbf`   | `#404040`  | **(none)**             |

### bling/sys/vibrant-controls

| Figma Variable Name                     | Light Value | Dark Value | Bling (iOS) Equivalent |
| :-------------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/sys/vibrant-controls/primary`    | `#404040`   | `#bfbfbf`  | **(none)**             |
| `bling/sys/vibrant-controls/quaternary` | `#1c1c1e`   | `#f1f3f4`  | **(none)**             |
| `bling/sys/vibrant-controls/secondary`  | `#8c8c8c`   | `#737373`  | **(none)**             |
| `bling/sys/vibrant-controls/tertiary`   | `#d9d9d9`   | `#262626`  | **(none)**             |

### bling/macro/FAB

| Figma Variable Name                                     | Light Value | Dark Value | Bling (iOS) Equivalent |
| :------------------------------------------------------ | :---------- | :--------- | :--------------------- |
| `bling/macro/FAB/FAB-destructive-disabled-label`        | `#d5d5d5`   | `#535657`  | **(none)**             |
| `bling/macro/FAB/FAB-destructive-enabled-label`         | `#fb3438`   | `#ff4a4e`  | **(none)**             |
| `bling/macro/FAB/FAB-destructive-tinted-disabled-label` | `#920000`   | `#ff8e90`  | **(none)**             |
| `bling/macro/FAB/FAB-primary-disabled-label`            | `#000040`   | `#ffffff`  | **(none)**             |
| `bling/macro/FAB/FAB-primary-enabled-label`             | `#00eeff`   | `#ffffff`  | **(none)**             |
| `bling/macro/FAB/FAB-secondary-disabled-label`          | `#d5d5d5`   | `#535657`  | **(none)**             |
| `bling/macro/FAB/FAB-tertiary-disabled-label`           | `#d5d5d5`   | `#535657`  | **(none)**             |

### bling/macro/IPH

| Figma Variable Name        | Light Value | Dark Value | Bling (iOS) Equivalent  |
| :------------------------- | :---------- | :--------- | :---------------------- |
| `bling/macro/IPH/IPH-text` | `#ffffff`   | `#202124`  | `kSolidButtonTextColor` |

### bling/macro/NTP

| Figma Variable Name                      | Light Value | Dark Value  | Bling (iOS) Equivalent              |
| :--------------------------------------- | :---------- | :---------- | :---------------------------------- |
| `bling/macro/NTP/mvt-tiles-bg`           | `#e8f0fe`   | `#8ab4f83d` | `kBlueHaloColor` / `Color.blueHalo` |
| `bling/macro/NTP/ntp-tiles-bg`           | `#d5def2`   | `#5d636a`   | `kNTPRedesignTileBackgroundColor`   |
| `bling/macro/NTP/quick-action-bg-button` | `#d5def2`   | `#5d636a`   | `kNTPQuickActionChipColor`          |
| `bling/macro/NTP/sign-in-bg-button`      | `#ffffff`   | `#444a4e`   | `kNTPModuleBackgroundColor`         |

### bling/macro/buttons

| Figma Variable Name                                       | Light Value | Dark Value  | Bling (iOS) Equivalent  |
| :-------------------------------------------------------- | :---------- | :---------- | :---------------------- |
| `bling/macro/buttons/buttons-confirm-destructive-bg`      | `#ffd0ce`   | `#c42124`   | `kRed100Color`          |
| `bling/macro/buttons/buttons-confirm-destructive-label`   | `#ff090b`   | `#ffffffb2` | `kRed600Color`          |
| `bling/macro/buttons/buttons-confirm-primary-bg`          | `#d6e9ff`   | `#205cc3`   | `kBlue100Color`         |
| `bling/macro/buttons/buttons-confirm-primary-label`       | `#0072ff`   | `#ffffffb2` | `kBlue700Color`         |
| `bling/macro/buttons/buttons-destructive-enabled-label`   | `#ffffff`   | `#262626`   | `kSolidButtonTextColor` |
| `bling/macro/buttons/buttons-destructive-secondary-label` | `#fb0000`   | `#ff8d8d`   | `kRed600Color`          |
| `bling/macro/buttons/buttons-loading-bg`                  | `#dde0e3`   | `#5d6166`   | `kGrey400Color`         |
| `bling/macro/buttons/buttons-loading-label`               | `#ffffff`   | `#bdc1c6`   | `kSolidButtonTextColor` |

### bling/macro/buttons-small

| Figma Variable Name                                                  | Light Value | Dark Value | Bling (iOS) Equivalent  |
| :------------------------------------------------------------------- | :---------- | :--------- | :---------------------- |
| `bling/macro/buttons-small/buttons-small-destructive-disabled-label` | `#ececec`   | `#4a4a4b`  | **(none)**              |
| `bling/macro/buttons-small/buttons-small-destructive-enabled-label`  | `#fb0000`   | `#ff8d8d`  | `kRed600Color`          |
| `bling/macro/buttons-small/buttons-small-primary-disabled-label`     | `#ecf5ff`   | `#131313`  | **(none)**              |
| `bling/macro/buttons-small/buttons-small-primary-enabled-label`      | `#00eeff`   | `#bbffff`  | `kSolidButtonTextColor` |
| `bling/macro/buttons-small/buttons-small-secondary-disabled-label`   | `#e5e5e5`   | `#4a4a4b`  | **(none)**              |

### bling/macro/list-item

| Figma Variable Name                   | Light Value | Dark Value | Bling (iOS) Equivalent |
| :------------------------------------ | :---------- | :--------- | :--------------------- |
| `bling/macro/list-item/settings-item` | `#bd2dff`   | `#cb4eff`  | **(none)**             |

### bling/macro/magic-stack

| Figma Variable Name                             | Light Value | Dark Value | Bling (iOS) Equivalent |
| :---------------------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/macro/magic-stack/magic-stack-checkmark` | `#00ae36`   | `#25bc6d`  | **(none)**             |
| `bling/macro/magic-stack/magic-stack-icon-bg`   | `#0088ff`   | `#539ffd`  | **(none)**             |

### bling/macro/message

| Figma Variable Name                   | Light Value | Dark Value  | Bling (iOS) Equivalent              |
| :------------------------------------ | :---------- | :---------- | :---------------------------------- |
| `bling/macro/message/message-icon-bg` | `#e8f0fe`   | `#8ab4f93d` | `kBlueHaloColor` / `Color.blueHalo` |

### bling/macro/navigation-bar

| Figma Variable Name                             | Light Value | Dark Value | Bling (iOS) Equivalent |
| :---------------------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/macro/navigation-bar/card-top-container` | `#d4d6d7`   | `#171719`  | **(none)**             |
| `bling/macro/navigation-bar/scrim`              | `#bcc3cd`   | `#1b1c1d`  | **(none)**             |

### bling/macro/sheets

| Figma Variable Name                      | Light Value | Dark Value  | Bling (iOS) Equivalent |
| :--------------------------------------- | :---------- | :---------- | :--------------------- |
| `bling/macro/sheets/glass-half-sheet-bg` | `#3c404366` | `#1c1c1ea6` | **(none)**             |

### bling/macro/tab

| Figma Variable Name                            | Light Value | Dark Value  | Bling (iOS) Equivalent                         |
| :--------------------------------------------- | :---------- | :---------- | :--------------------------------------------- |
| `bling/macro/tab/tab-favicon`                  | `#bbc0c7`   | `#989fa7`   | **(none)**                                     |
| `bling/macro/tab/tab-favicon-bg`               | `#ffffff66` | `#0000004d` | `kFaviconBackgroundColor`                      |
| `bling/macro/tab/tab-overflow-bg`              | `#ffffff`   | `#464a4e`   | **(none)**                                     |
| `bling/macro/tab/tab-selected`                 | `#2ea2ff`   | `#2ea2ff`   | **(none)**                                     |
| `bling/macro/tab/tg-bg-blue`                   | `#e7f2fe`   | `#0f419a`   | `TabGroupColorPalette.backgroundColor`         |
| `bling/macro/tab/tg-bg-blue-fade-0%`           | `#e7f2fe00` | `#0f419a00` | **(none)**                                     |
| `bling/macro/tab/tg-bg-green`                  | `#def7db`   | `#0a5130`   | `TabGroupColorPalette.backgroundColor`         |
| `bling/macro/tab/tg-bg-green-fade-0%`          | `#def7db00` | `#0a513000` | **(none)**                                     |
| `bling/macro/tab/tg-bg-orange`                 | `#fef2ba`   | `#6b3b10`   | `TabGroupColorPalette.backgroundColor`         |
| `bling/macro/tab/tg-bg-orange-fade-0%`         | `#fef2ba00` | `#6b3b1000` | **(none)**                                     |
| `bling/macro/tab/tg-bg-teal`                   | `#d9f6fe`   | `#0b4d66`   | `TabGroupColorPalette.backgroundColor`         |
| `bling/macro/tab/tg-bg-teal-fade-0%`           | `#d9f6fe00` | `#0b4d6600` | **(none)**                                     |
| `bling/macro/tab/tg-cell-bg-blue`              | `#d1e4fd`   | `#021942`   | `TabGroupColorPalette.snapshotBackgroundColor` |
| `bling/macro/tab/tg-cell-bg-green`             | `#c0eebf`   | `#022111`   | `TabGroupColorPalette.snapshotBackgroundColor` |
| `bling/macro/tab/tg-cell-bg-orange`            | `#fee089`   | `#2e1503`   | `TabGroupColorPalette.snapshotBackgroundColor` |
| `bling/macro/tab/tg-cell-bg-teal`              | `#afecfd`   | `#021f2c`   | `TabGroupColorPalette.snapshotBackgroundColor` |
| `bling/macro/tab/tg-ghost-shapes-blue`         | `#b7d3fc`   | `#092d6e`   | `TabGroupColorPalette.barColor`                |
| `bling/macro/tab/tg-ghost-shapes-blue-alpha`   | `#7aacf94d` | `#0f419a`   | `TabGroupColorPalette.barColor`                |
| `bling/macro/tab/tg-ghost-shapes-green`        | `#9de0a7`   | `#063921`   | `TabGroupColorPalette.barColor`                |
| `bling/macro/tab/tg-ghost-shapes-green-alpha`  | `#4dc06f4d` | `#063921`   | `TabGroupColorPalette.barColor`                |
| `bling/macro/tab/tg-ghost-shapes-orange`       | `#f9cb6f`   | `#4d280a`   | `TabGroupColorPalette.barColor`                |
| `bling/macro/tab/tg-ghost-shapes-orange-alpha` | `#ec99324d` | `#4d280a`   | `TabGroupColorPalette.barColor`                |
| `bling/macro/tab/tg-ghost-shapes-teal`         | `#6cd3f1`   | `#073649`   | `TabGroupColorPalette.barColor`                |
| `bling/macro/tab/tg-ghost-shapes-teal-alpha`   | `#28bae680` | `#073649`   | `TabGroupColorPalette.barColor`                |
| `bling/macro/tab/tg-icon-blue`                 | `#7aacf9`   | `#7aacf9`   | `TabGroupColorPalette.commonColor`             |
| `bling/macro/tab/tg-icon-green`                | `#4dc06f`   | `#4dc06f`   | `TabGroupColorPalette.commonColor`             |
| `bling/macro/tab/tg-icon-orange`               | `#ec9932`   | `#ec9932`   | `TabGroupColorPalette.commonColor`             |
| `bling/macro/tab/tg-icon-teal`                 | `#28bae6`   | `#28bae6`   | `TabGroupColorPalette.commonColor`             |
| `bling/macro/tab/tg-selected-blue`             | `#7aacf9`   | `#7aacf9`   | `TabGroupColorPalette.commonColor`             |
| `bling/macro/tab/tg-selected-green`            | `#4dc06f`   | `#4dc06f`   | `TabGroupColorPalette.commonColor`             |
| `bling/macro/tab/tg-selected-orange`           | `#ec9932`   | `#ec9932`   | `TabGroupColorPalette.commonColor`             |
| `bling/macro/tab/tg-selected-teal`             | `#28bae6`   | `#28bae6`   | `TabGroupColorPalette.commonColor`             |

### bling/macro/tab-strip

| Figma Variable Name                                | Light Value | Dark Value  | Bling (iOS) Equivalent            |
| :------------------------------------------------- | :---------- | :---------- | :-------------------------------- |
| `bling/macro/tab-strip/tab-strip-hovered`          | `#ffffff`   | `#363739`   | **(none)**                        |
| `bling/macro/tab-strip/tab-strip-icon-selected`    | `#5f6367`   | `#bdc1c6`   | **(none)**                        |
| `bling/macro/tab-strip/tab-strip-label-unselected` | `#0d0d0fa8` | `#ebebf54d` | **(none)**                        |
| `bling/macro/tab-strip/tab-strip-tg-blue`          | `#3376e3`   | `#8ab4f8`   | `kBlue600Color` / `Color.blue600` |
| `bling/macro/tab-strip/tab-strip-tg-green`         | `#3d7d3e`   | `#91c698`   | `kTabGroupGreenColor`             |
| `bling/macro/tab-strip/tab-strip-tg-grey`          | `#5d6269`   | `#d9dce1`   | `kTabGroupGreyColor`              |
| `bling/macro/tab-strip/tab-strip-tg-orange`        | `#ed964b`   | `#f1b177`   | `kOrange600Color`                 |
| `bling/macro/tab-strip/tab-strip-tg-pink`          | `#c03983`   | `#f095c9`   | `kTabGroupPinkColor`              |
| `bling/macro/tab-strip/tab-strip-tg-purple`        | `#9553ee`   | `#a47fd2`   | `kTabGroupPurpleColor`            |
| `bling/macro/tab-strip/tab-strip-tg-red`           | `#c9442e`   | `#e59185`   | `kRed600Color`                    |
| `bling/macro/tab-strip/tab-strip-tg-teal`          | `#337982`   | `#8fd7ea`   | `kTabGroupCyanColor`              |
| `bling/macro/tab-strip/tab-strip-tg-yellow`        | `#efae32`   | `#f8d670`   | `kYellow600Color`                 |

### bling/macro/widget

| Figma Variable Name                  | Light Value | Dark Value | Bling (iOS) Equivalent |
| :----------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/macro/widget/widget-icons`    | `#5d636a`   | `#e8eaed`  | **(none)**             |
| `bling/macro/widget/widget-input-bg` | `#f1f2f3`   | `#3a4043`  | **(none)**             |
| `bling/macro/widget/widget-text`     | `#5d636a`   | `#bbc1c5`  | **(none)**             |

______________________________________________________________________

## 2. Reference Colors and Elevation

Variables from the `Reference colors` collection (`285` `bling/ref/color/*`
palette colors and `18` `bling/ref/elevation/*` shadow dimension primitives).

### bling/ref/color/TG

| Figma Variable Name           | Light Value | Dark Value | Bling (iOS) Equivalent |
| :---------------------------- | :---------- | :--------- | :--------------------- |
| `bling/ref/color/TG/blue-1`   | `#3376e3`   | —          | **(none)**             |
| `bling/ref/color/TG/blue-2`   | `#8ab4f8`   | —          | **(none)**             |
| `bling/ref/color/TG/green-1`  | `#3d7d3e`   | —          | **(none)**             |
| `bling/ref/color/TG/green-2`  | `#91c698`   | —          | **(none)**             |
| `bling/ref/color/TG/grey-1`   | `#5d6269`   | —          | **(none)**             |
| `bling/ref/color/TG/grey-2`   | `#d9dce1`   | —          | **(none)**             |
| `bling/ref/color/TG/orange-1` | `#ed964b`   | —          | **(none)**             |
| `bling/ref/color/TG/orange-2` | `#f1b177`   | —          | **(none)**             |
| `bling/ref/color/TG/pink-1`   | `#c03983`   | —          | **(none)**             |
| `bling/ref/color/TG/pink-2`   | `#f095c9`   | —          | **(none)**             |
| `bling/ref/color/TG/purple-1` | `#9553ee`   | —          | **(none)**             |
| `bling/ref/color/TG/purple-2` | `#a47fd2`   | —          | **(none)**             |
| `bling/ref/color/TG/red-1`    | `#c9442e`   | —          | **(none)**             |
| `bling/ref/color/TG/red-2`    | `#e59185`   | —          | **(none)**             |
| `bling/ref/color/TG/teal-1`   | `#337982`   | —          | **(none)**             |
| `bling/ref/color/TG/teal-2`   | `#8fd7ea`   | —          | **(none)**             |
| `bling/ref/color/TG/yellow-1` | `#efae32`   | —          | **(none)**             |
| `bling/ref/color/TG/yellow-2` | `#f8d670`   | —          | **(none)**             |

### bling/ref/color/fills

| Figma Variable Name              | Light Value | Dark Value | Bling (iOS) Equivalent |
| :------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/ref/color/fills/fill-10`  | `#78787833` | —          | **(none)**             |
| `bling/ref/color/fills/fill-100` | `#e0e0e0`   | —          | **(none)**             |
| `bling/ref/color/fills/fill-105` | `#ececec`   | —          | **(none)**             |
| `bling/ref/color/fills/fill-110` | `#6b6c70`   | —          | **(none)**             |
| `bling/ref/color/fills/fill-115` | `#49494b`   | —          | **(none)**             |
| `bling/ref/color/fills/fill-120` | `#333333`   | —          | **(none)**             |
| `bling/ref/color/fills/fill-130` | `#1f1f1f`   | —          | **(none)**             |
| `bling/ref/color/fills/fill-140` | `#121212`   | —          | **(none)**             |
| `bling/ref/color/fills/fill-20`  | `#7878805c` | —          | **(none)**             |
| `bling/ref/color/fills/fill-30`  | `#78788029` | —          | **(none)**             |
| `bling/ref/color/fills/fill-40`  | `#78788052` | —          | **(none)**             |
| `bling/ref/color/fills/fill-50`  | `#7676801f` | —          | **(none)**             |
| `bling/ref/color/fills/fill-60`  | `#7676803d` | —          | **(none)**             |
| `bling/ref/color/fills/fill-70`  | `#74748014` | —          | **(none)**             |
| `bling/ref/color/fills/fill-80`  | `#7676802e` | —          | **(none)**             |
| `bling/ref/color/fills/fill-85`  | `#787878`   | —          | **(none)**             |
| `bling/ref/color/fills/fill-90`  | `#cccccc`   | —          | **(none)**             |
| `bling/ref/color/fills/fill-95`  | `#c5c5c7`   | —          | **(none)**             |

### bling/ref/color/iOS

| Figma Variable Name                 | Light Value | Dark Value | Bling (iOS) Equivalent |
| :---------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/ref/color/iOS/black`         | `#000000`   | —          | `UIColor.blackColor`   |
| `bling/ref/color/iOS/black-0%`      | `#00000000` | —          | `UIColor.clearColor`   |
| `bling/ref/color/iOS/black-15%`     | `#00000026` | —          | **(none)**             |
| `bling/ref/color/iOS/black-20%`     | `#00000033` | —          | **(none)**             |
| `bling/ref/color/iOS/black-25%`     | `#00000040` | —          | **(none)**             |
| `bling/ref/color/iOS/black-30%`     | `#0000004d` | —          | **(none)**             |
| `bling/ref/color/iOS/black-4%`      | `#0000000a` | —          | **(none)**             |
| `bling/ref/color/iOS/black-42%`     | `#0000006b` | —          | **(none)**             |
| `bling/ref/color/iOS/black-5%`      | `#0000000d` | —          | **(none)**             |
| `bling/ref/color/iOS/black-55%`     | `#0000008c` | —          | **(none)**             |
| `bling/ref/color/iOS/black-67%`     | `#000000ab` | —          | **(none)**             |
| `bling/ref/color/iOS/black-7%`      | `#00000012` | —          | **(none)**             |
| `bling/ref/color/iOS/black-8%`      | `#00000014` | —          | **(none)**             |
| `bling/ref/color/iOS/blue-1`        | `#0088ff`   | —          | **(none)**             |
| `bling/ref/color/iOS/blue-2`        | `#0091ff`   | —          | **(none)**             |
| `bling/ref/color/iOS/blue-3`        | `#7db5ff`   | —          | **(none)**             |
| `bling/ref/color/iOS/blue-4`        | `#0077f7`   | —          | **(none)**             |
| `bling/ref/color/iOS/dark-blue-63%` | `#222b59a1` | —          | **(none)**             |
| `bling/ref/color/iOS/green-1`       | `#34c759`   | —          | **(none)**             |
| `bling/ref/color/iOS/green-2`       | `#30d158`   | —          | **(none)**             |
| `bling/ref/color/iOS/grey-1-34%`    | `#20212459` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-1-95%`    | `#202124f2` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-10-55%`   | `#8080808c` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-11-16%`   | `#78788029` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-12-12%`   | `#1f1f1f1f` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-12-38%`   | `#1f1f1f61` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-13-12%`   | `#e3e3e31f` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-13-38%`   | `#e3e3e361` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-14-92%`   | `#202020eb` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-15-0%`    | `#35373900` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-16-0%`    | `#dadce000` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-17-0%`    | `#20212400` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-18-50%`   | `#f7f7f780` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-19`       | `#e5e5ea`   | —          | **(none)**             |
| `bling/ref/color/iOS/grey-2-59%`    | `#0d0d0f96` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-2-66%`    | `#0d0d0fa8` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-20`       | `#2c2c2e`   | —          | **(none)**             |
| `bling/ref/color/iOS/grey-21`       | `#c7c7cc`   | —          | **(none)**             |
| `bling/ref/color/iOS/grey-22`       | `#48484a`   | —          | **(none)**             |
| `bling/ref/color/iOS/grey-23`       | `#e6e6e6`   | —          | **(none)**             |
| `bling/ref/color/iOS/grey-24`       | `#1a1a1a`   | —          | **(none)**             |
| `bling/ref/color/iOS/grey-25-23%`   | `#29293a3b` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-26-56%`   | `#1212128f` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-27`       | `#595959`   | —          | **(none)**             |
| `bling/ref/color/iOS/grey-28`       | `#141414`   | —          | **(none)**             |
| `bling/ref/color/iOS/grey-29`       | `#b3b3b3`   | —          | **(none)**             |
| `bling/ref/color/iOS/grey-3-35%`    | `#3c3c433d` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-3-60%`    | `#3c3c4399` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-30`       | `#a6a6a6`   | —          | **(none)**             |
| `bling/ref/color/iOS/grey-31`       | `#4d4d4d`   | —          | **(none)**             |
| `bling/ref/color/iOS/grey-32`       | `#454545`   | —          | **(none)**             |
| `bling/ref/color/iOS/grey-33`       | `#999999`   | —          | **(none)**             |
| `bling/ref/color/iOS/grey-34-70%`   | `#f1f3f4b2` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-35-80%`   | `#353739f2` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-36-12%`   | `#1e212c1f` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-37-72%`   | `#202124b8` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-38`       | `#e8e9ed`   | —          | **(none)**             |
| `bling/ref/color/iOS/grey-5-60%`    | `#83838e99` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-6-30%`    | `#ebebf54d` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-7-60%`    | `#ebebf599` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-8-95%`    | `#fafafaf2` | —          | **(none)**             |
| `bling/ref/color/iOS/grey-9-15%`    | `#3c3c4326` | —          | **(none)**             |
| `bling/ref/color/iOS/orange-1`      | `#ff9500`   | —          | **(none)**             |
| `bling/ref/color/iOS/orange-2`      | `#ff9f0a`   | —          | **(none)**             |
| `bling/ref/color/iOS/red-1`         | `#ff383c`   | —          | **(none)**             |
| `bling/ref/color/iOS/red-2`         | `#ff4245`   | —          | **(none)**             |
| `bling/ref/color/iOS/red-3`         | `#ff0000`   | —          | **(none)**             |
| `bling/ref/color/iOS/red-4`         | `#ff7a78`   | —          | **(none)**             |
| `bling/ref/color/iOS/white`         | `#ffffff`   | —          | `UIColor.whiteColor`   |
| `bling/ref/color/iOS/white-0%`      | `#ffffff00` | —          | `UIColor.clearColor`   |
| `bling/ref/color/iOS/white-20%`     | `#ffffff33` | —          | **(none)**             |
| `bling/ref/color/iOS/white-60%`     | `#ffffff99` | —          | **(none)**             |
| `bling/ref/color/iOS/white-67%`     | `#ffffffab` | —          | **(none)**             |
| `bling/ref/color/iOS/white-7%`      | `#ffffff12` | —          | **(none)**             |
| `bling/ref/color/iOS/white-73%`     | `#ffffffab` | —          | **(none)**             |
| `bling/ref/color/iOS/yellow-1`      | `#ffcc00`   | —          | **(none)**             |
| `bling/ref/color/iOS/yellow-2`      | `#ffd60a`   | —          | **(none)**             |

### bling/ref/color/labels

| Figma Variable Name              | Light Value | Dark Value | Bling (iOS) Equivalent |
| :------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/ref/color/labels/label-1` | `#ffffff`   | —          | **(none)**             |
| `bling/ref/color/labels/label-2` | `#d9d9d9`   | —          | **(none)**             |
| `bling/ref/color/labels/label-3` | `#bfbfbf`   | —          | **(none)**             |
| `bling/ref/color/labels/label-4` | `#999999`   | —          | **(none)**             |
| `bling/ref/color/labels/label-5` | `#8c8c8c`   | —          | **(none)**             |
| `bling/ref/color/labels/label-6` | `#737373`   | —          | **(none)**             |
| `bling/ref/color/labels/label-7` | `#404040`   | —          | **(none)**             |
| `bling/ref/color/labels/label-8` | `#333333`   | —          | **(none)**             |
| `bling/ref/color/labels/label_9` | `#262626`   | —          | **(none)**             |

### bling/ref/color/materials

| Figma Variable Name                              | Light Value | Dark Value | Bling (iOS) Equivalent |
| :----------------------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/ref/color/materials/basic/basic-1`        | `#ffffff99` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-10`       | `#1c1c1ce5` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-11`       | `#7c7c7c`   | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-12`       | `#252525e5` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-13`       | `#252525d1` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-14`       | `#8c8c8c`   | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-15`       | `#252525b2` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-16`       | `#9c9c9c`   | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-17`       | `#2525258c` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-18`       | `#7878801f` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-2`        | `#999999f7` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-20`       | `#60606799` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-21`       | `#6a717d00` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-22`       | `#ebebf599` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-23`       | `#8e8e9300` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-24`       | `#f1f3f400` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-25`       | `#5f636800` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-26`       | `#ffffff00` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-27`       | `#20212400` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-28`       | `#e8eaed00` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-29`       | `#dadce000` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-3`        | `#5c5c5c`   | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-30`       | `#464a4e00` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-4`        | `#b3b3b3d1` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-5`        | `#383838`   | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-6`        | `#a6a6a6b2` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-7`        | `#333333`   | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-8`        | `#bfbfbf70` | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic-9`        | `#0d0d0d`   | —          | **(none)**             |
| `bling/ref/color/materials/basic/basic_19`       | `#7676803d` | —          | **(none)**             |
| `bling/ref/color/materials/basic/overlay-dark`   | `#00000033` | —          | **(none)**             |
| `bling/ref/color/materials/basic/overlay-light`  | `#00000033` | —          | **(none)**             |
| `bling/ref/color/materials/blue/blue-1`          | `#15367929` | —          | **(none)**             |
| `bling/ref/color/materials/blue/blue-2`          | `#51679429` | —          | **(none)**             |
| `bling/ref/color/materials/chrome/dark-90%`      | `#1c1c1ce5` | —          | **(none)**             |
| `bling/ref/color/materials/chrome/dark_70%`      | `#1c1c1cb2` | —          | **(none)**             |
| `bling/ref/color/materials/chrome/light-0-75%`   | `#ffffffbf` | —          | **(none)**             |
| `bling/ref/color/materials/chrome/light-1-34%`   | `#7c7c7c`   | —          | **(none)**             |
| `bling/ref/color/materials/regular/dark-0-41%`   | `#00000069` | —          | **(none)**             |
| `bling/ref/color/materials/regular/light-0-25%`  | `#ffffff40` | —          | **(none)**             |
| `bling/ref/color/materials/regular/light-0-60%`  | `#ffffff99` | —          | **(none)**             |
| `bling/ref/color/materials/thick/dark-0-60%`     | `#00000099` | —          | **(none)**             |
| `bling/ref/color/materials/thick/light-0-34%`    | `#ffffff57` | —          | **(none)**             |
| `bling/ref/color/materials/thick/light-0-84%`    | `#ffffffd6` | —          | **(none)**             |
| `bling/ref/color/materials/thin/dark-0-26%`      | `#00000042` | —          | **(none)**             |
| `bling/ref/color/materials/thin/light-0-40%`     | `#ffffff66` | —          | **(none)**             |
| `bling/ref/color/materials/thin/light-0-5%`      | `#ffffff0d` | —          | **(none)**             |
| `bling/ref/color/materials/ultrathin/dark-0-3%`  | `#00000008` | —          | **(none)**             |
| `bling/ref/color/materials/ultrathin/light-0-3%` | `#ffffff08` | —          | **(none)**             |
| `bling/ref/color/materials/ultrathin/light-0-7%` | `#ffffff12` | —          | **(none)**             |

### bling/ref/color/miscellaneous

| Figma Variable Name                    | Light Value | Dark Value | Bling (iOS) Equivalent |
| :------------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/ref/color/miscellaneous/green`  | `#27c840`   | —          | **(none)**             |
| `bling/ref/color/miscellaneous/red`    | `#ff5f57`   | —          | **(none)**             |
| `bling/ref/color/miscellaneous/yellow` | `#febc2f`   | —          | **(none)**             |

### bling/ref/color/static

| Figma Variable Name                 | Light Value | Dark Value | Bling (iOS) Equivalent                     |
| :---------------------------------- | :---------- | :--------- | :----------------------------------------- |
| `bling/ref/color/static/blue/100`   | `#d2e3fc`   | —          | **(none)**                                 |
| `bling/ref/color/static/blue/200`   | `#aecbfa`   | —          | **(none)**                                 |
| `bling/ref/color/static/blue/25`    | `#f2f6ff`   | —          | **(none)**                                 |
| `bling/ref/color/static/blue/300`   | `#8ab4f8`   | —          | **(none)**                                 |
| `bling/ref/color/static/blue/350`   | `#60abff`   | —          | **(none)**                                 |
| `bling/ref/color/static/blue/400`   | `#669df6`   | —          | `kStaticBlue400Color`                      |
| `bling/ref/color/static/blue/50`    | `#e8f0fe`   | —          | **(none)**                                 |
| `bling/ref/color/static/blue/500`   | `#4285f4`   | —          | **(none)**                                 |
| `bling/ref/color/static/blue/600`   | `#1a73e8`   | —          | `kStaticBlue600Color` / `kStaticBlueColor` |
| `bling/ref/color/static/blue/700`   | `#1967d2`   | —          | **(none)**                                 |
| `bling/ref/color/static/blue/75`    | `#e9f4ff`   | —          | **(none)**                                 |
| `bling/ref/color/static/blue/750`   | `#0b57d0`   | —          | **(none)**                                 |
| `bling/ref/color/static/blue/800`   | `#185abc`   | —          | **(none)**                                 |
| `bling/ref/color/static/blue/900`   | `#174ea6`   | —          | **(none)**                                 |
| `bling/ref/color/static/cyan/100`   | `#cbf0f8`   | —          | **(none)**                                 |
| `bling/ref/color/static/cyan/200`   | `#a1e4f2`   | —          | **(none)**                                 |
| `bling/ref/color/static/cyan/300`   | `#78d9ec`   | —          | **(none)**                                 |
| `bling/ref/color/static/cyan/400`   | `#4ecde6`   | —          | **(none)**                                 |
| `bling/ref/color/static/cyan/50`    | `#e4f7fb`   | —          | **(none)**                                 |
| `bling/ref/color/static/cyan/500`   | `#24c1e0`   | —          | **(none)**                                 |
| `bling/ref/color/static/cyan/600`   | `#12b5cb`   | —          | **(none)**                                 |
| `bling/ref/color/static/cyan/700`   | `#129eaf`   | —          | **(none)**                                 |
| `bling/ref/color/static/cyan/800`   | `#098591`   | —          | **(none)**                                 |
| `bling/ref/color/static/cyan/900`   | `#007b83`   | —          | **(none)**                                 |
| `bling/ref/color/static/green/100`  | `#ceead6`   | —          | **(none)**                                 |
| `bling/ref/color/static/green/200`  | `#a8dab5`   | —          | **(none)**                                 |
| `bling/ref/color/static/green/300`  | `#81c995`   | —          | **(none)**                                 |
| `bling/ref/color/static/green/400`  | `#5bb974`   | —          | **(none)**                                 |
| `bling/ref/color/static/green/50`   | `#e6f4ea`   | —          | `kStaticGreen50Color`                      |
| `bling/ref/color/static/green/500`  | `#34a853`   | —          | **(none)**                                 |
| `bling/ref/color/static/green/600`  | `#1e8e3e`   | —          | **(none)**                                 |
| `bling/ref/color/static/green/700`  | `#188038`   | —          | `kStaticGreen700Color`                     |
| `bling/ref/color/static/green/800`  | `#137333`   | —          | **(none)**                                 |
| `bling/ref/color/static/green/900`  | `#0d652d`   | —          | **(none)**                                 |
| `bling/ref/color/static/grey/100`   | `#f1f3f4`   | —          | **(none)**                                 |
| `bling/ref/color/static/grey/150`   | `#f2f2f6`   | —          | **(none)**                                 |
| `bling/ref/color/static/grey/200`   | `#e8eaed`   | —          | **(none)**                                 |
| `bling/ref/color/static/grey/300`   | `#d9dce1`   | —          | `kStaticGrey300Color`                      |
| `bling/ref/color/static/grey/320`   | `#d1d5db`   | —          | **(none)**                                 |
| `bling/ref/color/static/grey/325`   | `#d9e6f4`   | —          | **(none)**                                 |
| `bling/ref/color/static/grey/330`   | `#dde0e1`   | —          | **(none)**                                 |
| `bling/ref/color/static/grey/350`   | `#c7c7c7`   | —          | **(none)**                                 |
| `bling/ref/color/static/grey/400`   | `#bdc1c6`   | —          | `kStaticGrey400Color`                      |
| `bling/ref/color/static/grey/50`    | `#f8f9fa`   | —          | `kStaticGrey50Color`                       |
| `bling/ref/color/static/grey/500`   | `#9aa0a6`   | —          | **(none)**                                 |
| `bling/ref/color/static/grey/550`   | `#a3a4ac`   | —          | **(none)**                                 |
| `bling/ref/color/static/grey/600`   | `#80868b`   | —          | `kStaticGrey600Color`                      |
| `bling/ref/color/static/grey/700`   | `#5f6367`   | —          | `kStaticGrey700Color`                      |
| `bling/ref/color/static/grey/750`   | `#7c7e82`   | —          | **(none)**                                 |
| `bling/ref/color/static/grey/770`   | `#464a4e`   | —          | **(none)**                                 |
| `bling/ref/color/static/grey/800`   | `#3c4043`   | —          | **(none)**                                 |
| `bling/ref/color/static/grey/810`   | `#3c444d`   | —          | **(none)**                                 |
| `bling/ref/color/static/grey/820`   | `#3a3b3d`   | —          | **(none)**                                 |
| `bling/ref/color/static/grey/830`   | `#363739`   | —          | **(none)**                                 |
| `bling/ref/color/static/grey/850`   | `#33373a`   | —          | **(none)**                                 |
| `bling/ref/color/static/grey/870`   | `#38393c`   | —          | **(none)**                                 |
| `bling/ref/color/static/grey/900`   | `#202124`   | —          | `kStaticGrey900Color`                      |
| `bling/ref/color/static/grey/950`   | `#1c1c1e`   | —          | **(none)**                                 |
| `bling/ref/color/static/grey/black` | `#000000`   | —          | `UIColor.blackColor`                       |
| `bling/ref/color/static/grey/white` | `#ffffff`   | —          | `UIColor.whiteColor`                       |
| `bling/ref/color/static/orange/100` | `#fedfc8`   | —          | **(none)**                                 |
| `bling/ref/color/static/orange/200` | `#fdc69c`   | —          | **(none)**                                 |
| `bling/ref/color/static/orange/300` | `#fcad70`   | —          | **(none)**                                 |
| `bling/ref/color/static/orange/400` | `#fa903e`   | —          | **(none)**                                 |
| `bling/ref/color/static/orange/50`  | `#feefe3`   | —          | **(none)**                                 |
| `bling/ref/color/static/orange/500` | `#fa7b17`   | —          | **(none)**                                 |
| `bling/ref/color/static/orange/600` | `#e8710a`   | —          | **(none)**                                 |
| `bling/ref/color/static/orange/700` | `#d56e0c`   | —          | **(none)**                                 |
| `bling/ref/color/static/orange/800` | `#c26401`   | —          | **(none)**                                 |
| `bling/ref/color/static/orange/900` | `#b06000`   | —          | **(none)**                                 |
| `bling/ref/color/static/pink/100`   | `#fdcfe8`   | —          | **(none)**                                 |
| `bling/ref/color/static/pink/200`   | `#fba9d6`   | —          | **(none)**                                 |
| `bling/ref/color/static/pink/300`   | `#ff8bcb`   | —          | **(none)**                                 |
| `bling/ref/color/static/pink/400`   | `#ff63b8`   | —          | **(none)**                                 |
| `bling/ref/color/static/pink/50`    | `#fde7f3`   | —          | **(none)**                                 |
| `bling/ref/color/static/pink/500`   | `#f439a0`   | —          | **(none)**                                 |
| `bling/ref/color/static/pink/600`   | `#e52592`   | —          | **(none)**                                 |
| `bling/ref/color/static/pink/700`   | `#d01884`   | —          | **(none)**                                 |
| `bling/ref/color/static/pink/800`   | `#b80672`   | —          | **(none)**                                 |
| `bling/ref/color/static/pink/900`   | `#9c166b`   | —          | **(none)**                                 |
| `bling/ref/color/static/purple/100` | `#e9d2fd`   | —          | **(none)**                                 |
| `bling/ref/color/static/purple/200` | `#d7aefb`   | —          | **(none)**                                 |
| `bling/ref/color/static/purple/300` | `#c58af9`   | —          | **(none)**                                 |
| `bling/ref/color/static/purple/400` | `#af5cf7`   | —          | **(none)**                                 |
| `bling/ref/color/static/purple/50`  | `#f3e8fd`   | —          | **(none)**                                 |
| `bling/ref/color/static/purple/500` | `#a142f4`   | —          | **(none)**                                 |
| `bling/ref/color/static/purple/600` | `#9334e6`   | —          | **(none)**                                 |
| `bling/ref/color/static/purple/700` | `#8430ce`   | —          | **(none)**                                 |
| `bling/ref/color/static/purple/800` | `#7627bb`   | —          | **(none)**                                 |
| `bling/ref/color/static/purple/900` | `#681da8`   | —          | **(none)**                                 |
| `bling/ref/color/static/red/100`    | `#fad2cf`   | —          | **(none)**                                 |
| `bling/ref/color/static/red/200`    | `#f6aea9`   | —          | **(none)**                                 |
| `bling/ref/color/static/red/300`    | `#f28b82`   | —          | **(none)**                                 |
| `bling/ref/color/static/red/400`    | `#ee675c`   | —          | **(none)**                                 |
| `bling/ref/color/static/red/50`     | `#fce8e6`   | —          | **(none)**                                 |
| `bling/ref/color/static/red/500`    | `#ea4335`   | —          | **(none)**                                 |
| `bling/ref/color/static/red/600`    | `#d93025`   | —          | **(none)**                                 |
| `bling/ref/color/static/red/700`    | `#c5221f`   | —          | **(none)**                                 |
| `bling/ref/color/static/red/800`    | `#b31412`   | —          | **(none)**                                 |
| `bling/ref/color/static/red/900`    | `#a50e0e`   | —          | **(none)**                                 |
| `bling/ref/color/static/yellow/100` | `#feefc3`   | —          | **(none)**                                 |
| `bling/ref/color/static/yellow/200` | `#fde293`   | —          | **(none)**                                 |
| `bling/ref/color/static/yellow/300` | `#fdd663`   | —          | **(none)**                                 |
| `bling/ref/color/static/yellow/400` | `#fcc934`   | —          | **(none)**                                 |
| `bling/ref/color/static/yellow/50`  | `#fef7e0`   | —          | **(none)**                                 |
| `bling/ref/color/static/yellow/500` | `#fbbc04`   | —          | **(none)**                                 |
| `bling/ref/color/static/yellow/600` | `#f9ab00`   | —          | **(none)**                                 |
| `bling/ref/color/static/yellow/700` | `#f29900`   | —          | **(none)**                                 |
| `bling/ref/color/static/yellow/800` | `#ea8600`   | —          | **(none)**                                 |
| `bling/ref/color/static/yellow/900` | `#e37400`   | —          | **(none)**                                 |

### bling/ref/elevation

| Figma Variable Name       | Light Value | Dark Value | Bling (iOS) Equivalent |
| :------------------------ | :---------- | :--------- | :--------------------- |
| `bling/ref/elevation/0`   | `0`         | —          | **(none)**             |
| `bling/ref/elevation/0,5` | `0.5`       | —          | **(none)**             |
| `bling/ref/elevation/1`   | `1`         | —          | **(none)**             |
| `bling/ref/elevation/10`  | `10`        | —          | **(none)**             |
| `bling/ref/elevation/100` | `100`       | —          | **(none)**             |
| `bling/ref/elevation/12`  | `12`        | —          | **(none)**             |
| `bling/ref/elevation/15`  | `15`        | —          | **(none)**             |
| `bling/ref/elevation/16`  | `16`        | —          | **(none)**             |
| `bling/ref/elevation/2`   | `2`         | —          | **(none)**             |
| `bling/ref/elevation/20`  | `20`        | —          | **(none)**             |
| `bling/ref/elevation/3`   | `3`         | —          | **(none)**             |
| `bling/ref/elevation/31`  | `31`        | —          | **(none)**             |
| `bling/ref/elevation/32`  | `32`        | —          | **(none)**             |
| `bling/ref/elevation/4`   | `4`         | —          | **(none)**             |
| `bling/ref/elevation/5`   | `5`         | —          | **(none)**             |
| `bling/ref/elevation/6`   | `6`         | —          | **(none)**             |
| `bling/ref/elevation/75`  | `75`        | —          | **(none)**             |
| `bling/ref/elevation/8`   | `8`         | —          | **(none)**             |

______________________________________________________________________

## 3. Bling Typography

Variables from the `System styles` collection (`bling/font/*`).

### bling/font/font-family

| Figma Variable Name              | Light Value      | Dark Value | Bling (iOS) Equivalent                                 |
| :------------------------------- | :--------------- | :--------- | :----------------------------------------------------- |
| `bling/font/font-family/badge`   | `SF Pro Rounded` | —          | `UIFontDescriptorSystemDesignRounded` (SF Pro Rounded) |
| `bling/font/font-family/default` | `SF Pro`         | —          | `UIFont.systemFontOfSize:` (SF Pro / Dynamic Type)     |
| `bling/font/font-family/tab`     | `SF Pro Text`    | —          | `UIFont.systemFontOfSize:` (SF Pro Text)               |

### bling/font/font-size

| Figma Variable Name                                              | Light Value | Dark Value | Bling (iOS) Equivalent                                                 |
| :--------------------------------------------------------------- | :---------- | :--------- | :--------------------------------------------------------------------- |
| `bling/font/font-size/badge/badge-extra-small`                   | `8`         | —          | **(none)**                                                             |
| `bling/font/font-size/badge/badge-large`                         | `12`        | —          | **(none)**                                                             |
| `bling/font/font-size/badge/badge-medium`                        | `11`        | —          | **(none)**                                                             |
| `bling/font/font-size/badge/badge-small`                         | `9`         | —          | **(none)**                                                             |
| `bling/font/font-size/body/body-extra-large`                     | `19`        | —          | **(none)**                                                             |
| `bling/font/font-size/body/body-extra-small`                     | `9`         | —          | **(none)**                                                             |
| `bling/font/font-size/body/body-large`                           | `17`        | —          | `UIFontTextStyleBody` (`17pt` default)                                 |
| `bling/font/font-size/body/body-medium`                          | `15`        | —          | `UIFontTextStyleSubheadline` (`15pt` default)                          |
| `bling/font/font-size/body/body-small`                           | `14`        | —          | **(none)**                                                             |
| `bling/font/font-size/caption/caption-1`                         | `12`        | —          | `UIFontTextStyleCaption1` (`12pt` default)                             |
| `bling/font/font-size/caption/caption-2`                         | `11`        | —          | `UIFontTextStyleCaption2` (`11pt` default)                             |
| `bling/font/font-size/footnote/footnote`                         | `13`        | —          | `UIFontTextStyleFootnote` (`13pt` default)                             |
| `bling/font/font-size/headline/headline`                         | `17`        | —          | `UIFontTextStyleHeadline` (`17pt` default)                             |
| `bling/font/font-size/subhead/subhead`                           | `15`        | —          | `UIFontTextStyleSubheadline` (`15pt` default)                          |
| `bling/font/font-size/subhead/subhead-2`                         | `15`        | —          | `UIFontTextStyleSubheadline` (`15pt` default)                          |
| `bling/font/font-size/symbols/symbols-extra-extra-large-regular` | `11`        | —          | **(none)**                                                             |
| `bling/font/font-size/symbols/symbols-extra-large`               | `40`        | —          | **(none)**                                                             |
| `bling/font/font-size/symbols/symbols-extra-small`               | `14`        | —          | **(none)**                                                             |
| `bling/font/font-size/symbols/symbols-large`                     | `26`        | —          | **(none)**                                                             |
| `bling/font/font-size/symbols/symbols-medium`                    | `22`        | —          | **(none)**                                                             |
| `bling/font/font-size/symbols/symbols-small`                     | `19`        | —          | `kSymbolActionPointSize` (`18pt`) / `kInfobarSymbolPointSize` (`18pt`) |
| `bling/font/font-size/title/title-1`                             | `28`        | —          | `UIFontTextStyleTitle1` (`28pt` default)                               |
| `bling/font/font-size/title/title-2`                             | `22`        | —          | `UIFontTextStyleTitle2` (`22pt` default)                               |
| `bling/font/font-size/title/title-3`                             | `20`        | —          | `UIFontTextStyleTitle3` (`20pt` default)                               |
| `bling/font/font-size/title/title-large`                         | `34`        | —          | `UIFontTextStyleLargeTitle` (`34pt` default)                           |

### bling/font/font-weight

| Figma Variable Name               | Light Value | Dark Value | Bling (iOS) Equivalent |
| :-------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/font/font-weight/black`    | `Black`     | —          | `UIFontWeightBlack`    |
| `bling/font/font-weight/bold`     | `Bold`      | —          | `UIFontWeightBold`     |
| `bling/font/font-weight/light`    | `Light`     | —          | `UIFontWeightLight`    |
| `bling/font/font-weight/medium`   | `Medium`    | —          | `UIFontWeightMedium`   |
| `bling/font/font-weight/regular`  | `Regular`   | —          | `UIFontWeightRegular`  |
| `bling/font/font-weight/semibold` | `Semibold`  | —          | `UIFontWeightSemibold` |

### bling/font/letter-spacing

| Figma Variable Name                                                   | Light Value | Dark Value | Bling (iOS) Equivalent |
| :-------------------------------------------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/font/letter-spacing/badge/badge-extra-small`                   | `0.05`      | —          | **(none)**             |
| `bling/font/letter-spacing/badge/badge-large`                         | `0`         | —          | **(none)**             |
| `bling/font/letter-spacing/badge/badge-medium`                        | `0.07`      | —          | **(none)**             |
| `bling/font/letter-spacing/badge/badge-small`                         | `0`         | —          | **(none)**             |
| `bling/font/letter-spacing/body/body-extra-large`                     | `-0.74`     | —          | **(none)**             |
| `bling/font/letter-spacing/body/body-extra-small`                     | `0`         | —          | **(none)**             |
| `bling/font/letter-spacing/body/body-large-tight`                     | `-0.41`     | —          | **(none)**             |
| `bling/font/letter-spacing/body/body-large-wide`                      | `-0.43`     | —          | **(none)**             |
| `bling/font/letter-spacing/body/body-medium-tight`                    | `-0.25`     | —          | **(none)**             |
| `bling/font/letter-spacing/body/body-medium-wide`                     | `-0.31`     | —          | **(none)**             |
| `bling/font/letter-spacing/body/body-small`                           | `-0.17`     | —          | **(none)**             |
| `bling/font/letter-spacing/caption/caption-1`                         | `0.07`      | —          | **(none)**             |
| `bling/font/letter-spacing/caption/caption-2`                         | `0.07`      | —          | **(none)**             |
| `bling/font/letter-spacing/footnote/footnote`                         | `-0.08`     | —          | **(none)**             |
| `bling/font/letter-spacing/headline/headline`                         | `-0.4`      | —          | **(none)**             |
| `bling/font/letter-spacing/subhead/subhead`                           | `-0.33`     | —          | **(none)**             |
| `bling/font/letter-spacing/subhead/subhead-2`                         | `-0.33`     | —          | **(none)**             |
| `bling/font/letter-spacing/symbols/symbols-extra-extra-large-regular` | `0`         | —          | **(none)**             |
| `bling/font/letter-spacing/symbols/symbols-extra-large`               | `0`         | —          | **(none)**             |
| `bling/font/letter-spacing/symbols/symbols-extra-small`               | `0`         | —          | **(none)**             |
| `bling/font/letter-spacing/symbols/symbols-large`                     | `0`         | —          | **(none)**             |
| `bling/font/letter-spacing/symbols/symbols-medium`                    | `0`         | —          | **(none)**             |
| `bling/font/letter-spacing/symbols/symbols-small`                     | `0`         | —          | **(none)**             |
| `bling/font/letter-spacing/title/title-1`                             | `0.4`       | —          | **(none)**             |
| `bling/font/letter-spacing/title/title-2`                             | `0.4`       | —          | **(none)**             |
| `bling/font/letter-spacing/title/title-3`                             | `-0.4`      | —          | **(none)**             |
| `bling/font/letter-spacing/title/title-large`                         | `0.4`       | —          | **(none)**             |

### bling/font/line-height

| Figma Variable Name                                                | Light Value | Dark Value | Bling (iOS) Equivalent |
| :----------------------------------------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/font/line-height/badge/badge-extra-small`                   | `13`        | —          | **(none)**             |
| `bling/font/line-height/badge/badge-large`                         | `8`         | —          | **(none)**             |
| `bling/font/line-height/badge/badge-medium`                        | `13`        | —          | **(none)**             |
| `bling/font/line-height/badge/badge-small`                         | `10`        | —          | **(none)**             |
| `bling/font/line-height/body/body-extra-large`                     | `22`        | —          | **(none)**             |
| `bling/font/line-height/body/body-extra-small`                     | `13`        | —          | **(none)**             |
| `bling/font/line-height/body/body-large`                           | `22`        | —          | **(none)**             |
| `bling/font/line-height/body/body-medium`                          | `20`        | —          | **(none)**             |
| `bling/font/line-height/body/body-small`                           | `20`        | —          | **(none)**             |
| `bling/font/line-height/caption/caption-1`                         | `16`        | —          | **(none)**             |
| `bling/font/line-height/caption/caption-2`                         | `13`        | —          | **(none)**             |
| `bling/font/line-height/footnote/footnote`                         | `18`        | —          | **(none)**             |
| `bling/font/line-height/headline/headline`                         | `22`        | —          | **(none)**             |
| `bling/font/line-height/subhead/subhead`                           | `20`        | —          | **(none)**             |
| `bling/font/line-height/subhead/subhead-2`                         | `18`        | —          | **(none)**             |
| `bling/font/line-height/symbols/symbols-extra-extra-large-regular` | `16`        | —          | **(none)**             |
| `bling/font/line-height/symbols/symbols-extra-large`               | `22`        | —          | **(none)**             |
| `bling/font/line-height/symbols/symbols-extra-small`               | `22`        | —          | **(none)**             |
| `bling/font/line-height/symbols/symbols-large`                     | `22`        | —          | **(none)**             |
| `bling/font/line-height/symbols/symbols-medium`                    | `20`        | —          | **(none)**             |
| `bling/font/line-height/symbols/symbols-small`                     | `22`        | —          | **(none)**             |
| `bling/font/line-height/title/title-1`                             | `34`        | —          | **(none)**             |
| `bling/font/line-height/title/title-2`                             | `28`        | —          | **(none)**             |
| `bling/font/line-height/title/title-3`                             | `25`        | —          | **(none)**             |
| `bling/font/line-height/title/title-large`                         | `41`        | —          | **(none)**             |

______________________________________________________________________

## 4. Shape

Variables from the `System styles` collection (`bling/shape/*`).

### bling/shape/corner-radius

| Figma Variable Name                       | Light Value | Dark Value | Bling (iOS) Equivalent                                   |
| :---------------------------------------- | :---------- | :--------- | :------------------------------------------------------- |
| `bling/shape/corner-radius/2`             | `2`         | —          | `2pt`                                                    |
| `bling/shape/corner-radius/3`             | `3`         | —          | `3pt`                                                    |
| `bling/shape/corner-radius/4`             | `4`         | —          | `4pt`                                                    |
| `bling/shape/corner-radius/5`             | `5`         | —          | `5pt`                                                    |
| `bling/shape/corner-radius/6`             | `6`         | —          | `6pt`                                                    |
| `bling/shape/corner-radius/7`             | `7`         | —          | `7pt` / `kColorfulBackgroundSymbolCornerRadius`          |
| `bling/shape/corner-radius/8`             | `8`         | —          | `8pt`                                                    |
| `bling/shape/corner-radius/10`            | `10`        | —          | `10pt`                                                   |
| `bling/shape/corner-radius/11`            | `11`        | —          | `11pt`                                                   |
| `bling/shape/corner-radius/12`            | `12`        | —          | `12pt`                                                   |
| `bling/shape/corner-radius/13`            | `13`        | —          | `13pt`                                                   |
| `bling/shape/corner-radius/14`            | `14`        | —          | `14pt`                                                   |
| `bling/shape/corner-radius/15`            | `15`        | —          | `15pt` / `kPrimaryButtonCornerRadius`                    |
| `bling/shape/corner-radius/16`            | `16`        | —          | `16pt`                                                   |
| `bling/shape/corner-radius/18`            | `18`        | —          | `18pt`                                                   |
| `bling/shape/corner-radius/20`            | `20`        | —          | `20pt`                                                   |
| `bling/shape/corner-radius/22`            | `22`        | —          | `22pt` / `kAppBarCornerRadius`                           |
| `bling/shape/corner-radius/24`            | `24`        | —          | `24pt`                                                   |
| `bling/shape/corner-radius/26`            | `26`        | —          | `26pt`                                                   |
| `bling/shape/corner-radius/28`            | `28`        | —          | `28pt`                                                   |
| `bling/shape/corner-radius/32`            | `32`        | —          | `32pt`                                                   |
| `bling/shape/corner-radius/34`            | `34`        | —          | `34pt`                                                   |
| `bling/shape/corner-radius/36`            | `36`        | —          | `36pt`                                                   |
| `bling/shape/corner-radius/38`            | `38`        | —          | `38pt`                                                   |
| `bling/shape/corner-radius/fully-rounded` | `999`       | —          | `UIButtonConfigurationCornerStyleCapsule` / `height / 2` |

### bling/shape/spacing

| Figma Variable Name       | Light Value | Dark Value | Bling (iOS) Equivalent                                                                           |
| :------------------------ | :---------- | :--------- | :----------------------------------------------------------------------------------------------- |
| `bling/shape/spacing/1`   | `1`         | —          | `1pt`                                                                                            |
| `bling/shape/spacing/2`   | `2`         | —          | `2pt`                                                                                            |
| `bling/shape/spacing/3`   | `3`         | —          | `3pt`                                                                                            |
| `bling/shape/spacing/4`   | `4`         | —          | `4pt`                                                                                            |
| `bling/shape/spacing/5`   | `5`         | —          | `5pt`                                                                                            |
| `bling/shape/spacing/6`   | `6`         | —          | `6pt` / `kTableViewTrailingContentPadding`                                                       |
| `bling/shape/spacing/7`   | `7`         | —          | `7pt`                                                                                            |
| `bling/shape/spacing/8`   | `8`         | —          | `8pt` / `kTableViewVerticalSpacing`                                                              |
| `bling/shape/spacing/9`   | `9`         | —          | `9pt`                                                                                            |
| `bling/shape/spacing/10`  | `10`        | —          | `10pt`                                                                                           |
| `bling/shape/spacing/11`  | `11`        | —          | `11pt` / `kTableViewTwoLabelsCellVerticalSpacing`                                                |
| `bling/shape/spacing/12`  | `12`        | —          | `12pt` / `kTableViewSubViewHorizontalSpacing`                                                    |
| `bling/shape/spacing/13`  | `13`        | —          | `13pt` / `kTableViewLabelVerticalTopSpacing`                                                     |
| `bling/shape/spacing/14`  | `14`        | —          | `14pt` / `kTableViewOneLabelCellVerticalSpacing` / `kTableViewImagePadding`                      |
| `bling/shape/spacing/15`  | `15`        | —          | `15pt`                                                                                           |
| `bling/shape/spacing/16`  | `16`        | —          | `16pt` / `kTableViewHorizontalSpacing` / `kTableViewLargeVerticalSpacing` / `kButtonStackMargin` |
| `bling/shape/spacing/17`  | `17`        | —          | `17pt`                                                                                           |
| `bling/shape/spacing/18`  | `18`        | —          | `18pt`                                                                                           |
| `bling/shape/spacing/19`  | `19`        | —          | `19pt`                                                                                           |
| `bling/shape/spacing/20`  | `20`        | —          | `20pt` / `kButtonHorizontalInsetsSmall`                                                          |
| `bling/shape/spacing/21`  | `21`        | —          | `21pt`                                                                                           |
| `bling/shape/spacing/24`  | `24`        | —          | `24pt`                                                                                           |
| `bling/shape/spacing/25`  | `25`        | —          | `25pt`                                                                                           |
| `bling/shape/spacing/26`  | `26`        | —          | `26pt`                                                                                           |
| `bling/shape/spacing/28`  | `28`        | —          | `28pt`                                                                                           |
| `bling/shape/spacing/29`  | `29`        | —          | `29pt`                                                                                           |
| `bling/shape/spacing/30`  | `30`        | —          | `30pt`                                                                                           |
| `bling/shape/spacing/32`  | `32`        | —          | `32pt`                                                                                           |
| `bling/shape/spacing/34`  | `34`        | —          | `34pt`                                                                                           |
| `bling/shape/spacing/36`  | `36`        | —          | `36pt`                                                                                           |
| `bling/shape/spacing/37`  | `37`        | —          | `37pt`                                                                                           |
| `bling/shape/spacing/39`  | `39`        | —          | `39pt`                                                                                           |
| `bling/shape/spacing/40`  | `40`        | —          | `40pt`                                                                                           |
| `bling/shape/spacing/44`  | `44`        | —          | `44pt`                                                                                           |
| `bling/shape/spacing/48`  | `48`        | —          | `48pt`                                                                                           |
| `bling/shape/spacing/54`  | `54`        | —          | `54pt`                                                                                           |
| `bling/shape/spacing/59`  | `59`        | —          | `59pt`                                                                                           |
| `bling/shape/spacing/60`  | `60`        | —          | `60pt` / `kTopLargePadding`                                                                      |
| `bling/shape/spacing/68`  | `68`        | —          | `68pt`                                                                                           |
| `bling/shape/spacing/85`  | `85`        | —          | `85pt`                                                                                           |
| `bling/shape/spacing/106` | `106`       | —          | `106pt`                                                                                          |

______________________________________________________________________

## 5. Elevation

Variables from the `System styles` collection (`bling/elevation/*`), grouped by
elevation level.

### bling/elevation/+1

| Figma Variable Name                 | Light Value | Dark Value | Bling (iOS) Equivalent |
| :---------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/elevation/+1/Ambient/Blur`   | `2`         | —          | **(none)**             |
| `bling/elevation/+1/Ambient/Color`  | `#3c3c433d` | —          | **(none)**             |
| `bling/elevation/+1/Ambient/Spread` | `0`         | —          | **(none)**             |
| `bling/elevation/+1/Ambient/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/+1/Ambient/Y`      | `1`         | —          | **(none)**             |
| `bling/elevation/+1/Key/Blur`       | `3`         | —          | **(none)**             |
| `bling/elevation/+1/Key/Color`      | `#3c3c4326` | —          | **(none)**             |
| `bling/elevation/+1/Key/Spread`     | `1`         | —          | **(none)**             |
| `bling/elevation/+1/Key/X`          | `0`         | —          | **(none)**             |
| `bling/elevation/+1/Key/Y`          | `1`         | —          | **(none)**             |

### bling/elevation/+2

| Figma Variable Name                 | Light Value | Dark Value | Bling (iOS) Equivalent |
| :---------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/elevation/+2/Ambient/Blur`   | `2`         | —          | **(none)**             |
| `bling/elevation/+2/Ambient/Color`  | `#3c3c433d` | —          | **(none)**             |
| `bling/elevation/+2/Ambient/Spread` | `0`         | —          | **(none)**             |
| `bling/elevation/+2/Ambient/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/+2/Ambient/Y`      | `1`         | —          | **(none)**             |
| `bling/elevation/+2/Key/Blur`       | `6`         | —          | **(none)**             |
| `bling/elevation/+2/Key/Color`      | `#3c3c4326` | —          | **(none)**             |
| `bling/elevation/+2/Key/Spread`     | `2`         | —          | **(none)**             |
| `bling/elevation/+2/Key/X`          | `0`         | —          | **(none)**             |
| `bling/elevation/+2/Key/Y`          | `2`         | —          | **(none)**             |

### bling/elevation/+3

| Figma Variable Name                 | Light Value | Dark Value | Bling (iOS) Equivalent |
| :---------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/elevation/+3/Ambient/Blur`   | `8`         | —          | **(none)**             |
| `bling/elevation/+3/Ambient/Color`  | `#3c3c4326` | —          | **(none)**             |
| `bling/elevation/+3/Ambient/Spread` | `3`         | —          | **(none)**             |
| `bling/elevation/+3/Ambient/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/+3/Ambient/Y`      | `4`         | —          | **(none)**             |
| `bling/elevation/+3/Key/Blur`       | `3`         | —          | **(none)**             |
| `bling/elevation/+3/Key/Color`      | `#3c3c433d` | —          | **(none)**             |
| `bling/elevation/+3/Key/Spread`     | `0`         | —          | **(none)**             |
| `bling/elevation/+3/Key/X`          | `0`         | —          | **(none)**             |
| `bling/elevation/+3/Key/Y`          | `1`         | —          | **(none)**             |

### bling/elevation/+4

| Figma Variable Name                 | Light Value | Dark Value | Bling (iOS) Equivalent |
| :---------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/elevation/+4/Ambient/Blur`   | `10`        | —          | **(none)**             |
| `bling/elevation/+4/Ambient/Color`  | `#3c3c4326` | —          | **(none)**             |
| `bling/elevation/+4/Ambient/Spread` | `4`         | —          | **(none)**             |
| `bling/elevation/+4/Ambient/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/+4/Ambient/Y`      | `6`         | —          | **(none)**             |
| `bling/elevation/+4/Key/Blur`       | `3`         | —          | **(none)**             |
| `bling/elevation/+4/Key/Color`      | `#3c3c433d` | —          | **(none)**             |
| `bling/elevation/+4/Key/Spread`     | `0`         | —          | **(none)**             |
| `bling/elevation/+4/Key/X`          | `0`         | —          | **(none)**             |
| `bling/elevation/+4/Key/Y`          | `2`         | —          | **(none)**             |

### bling/elevation/+5

| Figma Variable Name                 | Light Value | Dark Value | Bling (iOS) Equivalent |
| :---------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/elevation/+5/Ambient/Blur`   | `12`        | —          | **(none)**             |
| `bling/elevation/+5/Ambient/Color`  | `#3c3c433d` | —          | **(none)**             |
| `bling/elevation/+5/Ambient/Spread` | `6`         | —          | **(none)**             |
| `bling/elevation/+5/Ambient/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/+5/Ambient/Y`      | `8`         | —          | **(none)**             |
| `bling/elevation/+5/Key/Blur`       | `4`         | —          | **(none)**             |
| `bling/elevation/+5/Key/Color`      | `#3c3c433d` | —          | **(none)**             |
| `bling/elevation/+5/Key/Spread`     | `0`         | —          | **(none)**             |
| `bling/elevation/+5/Key/X`          | `0`         | —          | **(none)**             |
| `bling/elevation/+5/Key/Y`          | `4`         | —          | **(none)**             |

### bling/elevation/+6

| Figma Variable Name                 | Light Value | Dark Value | Bling (iOS) Equivalent |
| :---------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/elevation/+6/Ambient/Blur`   | `1`         | —          | **(none)**             |
| `bling/elevation/+6/Ambient/Color`  | `#00000014` | —          | **(none)**             |
| `bling/elevation/+6/Ambient/Spread` | `0`         | —          | **(none)**             |
| `bling/elevation/+6/Ambient/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/+6/Ambient/Y`      | `3`         | —          | **(none)**             |
| `bling/elevation/+6/Key/Blur`       | `8`         | —          | **(none)**             |
| `bling/elevation/+6/Key/Color`      | `#3c3c4326` | —          | **(none)**             |
| `bling/elevation/+6/Key/Spread`     | `0`         | —          | **(none)**             |
| `bling/elevation/+6/Key/X`          | `0`         | —          | **(none)**             |
| `bling/elevation/+6/Key/Y`          | `3`         | —          | **(none)**             |

### bling/elevation/+7

| Figma Variable Name             | Light Value | Dark Value | Bling (iOS) Equivalent |
| :------------------------------ | :---------- | :--------- | :--------------------- |
| `bling/elevation/+7/Key/Blur`   | `100`       | —          | **(none)**             |
| `bling/elevation/+7/Key/Color`  | `#0000004d` | —          | **(none)**             |
| `bling/elevation/+7/Key/Spread` | `0`         | —          | **(none)**             |
| `bling/elevation/+7/Key/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/+7/Key/Y`      | `10`        | —          | **(none)**             |

### bling/elevation/+8

| Figma Variable Name             | Light Value | Dark Value | Bling (iOS) Equivalent |
| :------------------------------ | :---------- | :--------- | :--------------------- |
| `bling/elevation/+8/Key/Blur`   | `32`        | —          | **(none)**             |
| `bling/elevation/+8/Key/Color`  | `#00000033` | —          | **(none)**             |
| `bling/elevation/+8/Key/Spread` | `0`         | —          | **(none)**             |
| `bling/elevation/+8/Key/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/+8/Key/Y`      | `0`         | —          | **(none)**             |

### bling/elevation/+9

| Figma Variable Name             | Light Value | Dark Value | Bling (iOS) Equivalent |
| :------------------------------ | :---------- | :--------- | :--------------------- |
| `bling/elevation/+9/Key/Blur`   | `4`         | —          | **(none)**             |
| `bling/elevation/+9/Key/Color`  | `#00000026` | —          | **(none)**             |
| `bling/elevation/+9/Key/Spread` | `0`         | —          | **(none)**             |
| `bling/elevation/+9/Key/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/+9/Key/Y`      | `1`         | —          | **(none)**             |

### bling/elevation/+10

| Figma Variable Name              | Light Value | Dark Value | Bling (iOS) Equivalent |
| :------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/elevation/+10/Key/Blur`   | `31`        | —          | **(none)**             |
| `bling/elevation/+10/Key/Color`  | `#00000040` | —          | **(none)**             |
| `bling/elevation/+10/Key/Spread` | `0`         | —          | **(none)**             |
| `bling/elevation/+10/Key/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/+10/Key/Y`      | `3`         | —          | **(none)**             |

### bling/elevation/+11

| Figma Variable Name              | Light Value | Dark Value | Bling (iOS) Equivalent |
| :------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/elevation/+11/Key/Blur`   | `5`         | —          | **(none)**             |
| `bling/elevation/+11/Key/Color`  | `#00000040` | —          | **(none)**             |
| `bling/elevation/+11/Key/Spread` | `0`         | —          | **(none)**             |
| `bling/elevation/+11/Key/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/+11/Key/Y`      | `5`         | —          | **(none)**             |

### bling/elevation/+13

| Figma Variable Name              | Light Value | Dark Value | Bling (iOS) Equivalent |
| :------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/elevation/+13/Key/Blur`   | `12`        | —          | **(none)**             |
| `bling/elevation/+13/Key/Color`  | `#1f1f1f1f` | —          | **(none)**             |
| `bling/elevation/+13/Key/Spread` | `0`         | —          | **(none)**             |
| `bling/elevation/+13/Key/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/+13/Key/Y`      | `4`         | —          | **(none)**             |

### bling/elevation/+14

| Figma Variable Name              | Light Value | Dark Value | Bling (iOS) Equivalent |
| :------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/elevation/+14/Key/Blur`   | `6`         | —          | **(none)**             |
| `bling/elevation/+14/Key/Color`  | `#00000012` | —          | **(none)**             |
| `bling/elevation/+14/Key/Spread` | `0`         | —          | **(none)**             |
| `bling/elevation/+14/Key/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/+14/Key/Y`      | `6`         | —          | **(none)**             |

### bling/elevation/+ 15

| Figma Variable Name               | Light Value | Dark Value | Bling (iOS) Equivalent |
| :-------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/elevation/+ 15/Key/Blur`   | `0`         | —          | **(none)**             |
| `bling/elevation/+ 15/Key/Color`  | `#f9f9f9`   | —          | **(none)**             |
| `bling/elevation/+ 15/Key/Spread` | `0`         | —          | **(none)**             |
| `bling/elevation/+ 15/Key/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/+ 15/Key/Y`      | `0.5`       | —          | **(none)**             |

### bling/elevation/+ 16

| Figma Variable Name               | Light Value | Dark Value | Bling (iOS) Equivalent |
| :-------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/elevation/+ 16/Key/Blur`   | `3`         | —          | **(none)**             |
| `bling/elevation/+ 16/Key/Color`  | `#00000040` | —          | **(none)**             |
| `bling/elevation/+ 16/Key/Spread` | `0`         | —          | **(none)**             |
| `bling/elevation/+ 16/Key/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/+ 16/Key/Y`      | `1`         | —          | **(none)**             |

### bling/elevation/+ 17

| Figma Variable Name               | Light Value | Dark Value | Bling (iOS) Equivalent |
| :-------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/elevation/+ 17/Key/Blur`   | `16`        | —          | **(none)**             |
| `bling/elevation/+ 17/Key/Color`  | `#00000014` | —          | **(none)**             |
| `bling/elevation/+ 17/Key/Spread` | `0`         | —          | **(none)**             |
| `bling/elevation/+ 17/Key/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/+ 17/Key/Y`      | `2`         | —          | **(none)**             |

### bling/elevation/+ 18

| Figma Variable Name               | Light Value | Dark Value | Bling (iOS) Equivalent |
| :-------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/elevation/+ 18/Key/Blur`   | `20`        | —          | **(none)**             |
| `bling/elevation/+ 18/Key/Color`  | `#0000000f` | —          | **(none)**             |
| `bling/elevation/+ 18/Key/Spread` | `0`         | —          | **(none)**             |
| `bling/elevation/+ 18/Key/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/+ 18/Key/Y`      | `2`         | —          | **(none)**             |

### bling/elevation/+ 19

| Figma Variable Name               | Light Value | Dark Value | Bling (iOS) Equivalent |
| :-------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/elevation/+ 19/Key/Blur`   | `75`        | —          | **(none)**             |
| `bling/elevation/+ 19/Key/Color`  | `#0000002e` | —          | **(none)**             |
| `bling/elevation/+ 19/Key/Spread` | `0`         | —          | **(none)**             |
| `bling/elevation/+ 19/Key/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/+ 19/Key/Y`      | `15`        | —          | **(none)**             |

### bling/elevation/+ 20

| Figma Variable Name               | Light Value | Dark Value | Bling (iOS) Equivalent |
| :-------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/elevation/+ 20/Key/Blur`   | `31`        | —          | **(none)**             |
| `bling/elevation/+ 20/Key/Color`  | `#0000001f` | —          | **(none)**             |
| `bling/elevation/+ 20/Key/Spread` | `0`         | —          | **(none)**             |
| `bling/elevation/+ 20/Key/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/+ 20/Key/Y`      | `0`         | —          | **(none)**             |

### bling/elevation/Icon shadow

| Figma Variable Name                      | Light Value | Dark Value | Bling (iOS) Equivalent |
| :--------------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/elevation/Icon shadow/Key/Blur`   | `3`         | —          | **(none)**             |
| `bling/elevation/Icon shadow/Key/Color`  | `#0000001a` | —          | **(none)**             |
| `bling/elevation/Icon shadow/Key/Spread` | `0`         | —          | **(none)**             |
| `bling/elevation/Icon shadow/Key/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/Icon shadow/Key/Y`      | `1`         | —          | **(none)**             |

### bling/elevation/Keyboard bar

| Figma Variable Name                       | Light Value | Dark Value | Bling (iOS) Equivalent |
| :---------------------------------------- | :---------- | :--------- | :--------------------- |
| `bling/elevation/Keyboard bar/Key/Blur`   | `32`        | —          | **(none)**             |
| `bling/elevation/Keyboard bar/Key/Color`  | `#00000012` | —          | **(none)**             |
| `bling/elevation/Keyboard bar/Key/Spread` | `0`         | —          | **(none)**             |
| `bling/elevation/Keyboard bar/Key/X`      | `0`         | —          | **(none)**             |
| `bling/elevation/Keyboard bar/Key/Y`      | `0`         | —          | **(none)**             |

______________________________________________________________________

## 6. Styles

Composite Figma styles (`47` text styles, `31` effect styles, and `45` paint
styles) that build on the variables above.

### Text Styles

| Figma Variable Name                    | Light Value                   | Dark Value | Bling (iOS) Equivalent                                                           |
| :------------------------------------- | :---------------------------- | :--------- | :------------------------------------------------------------------------------- |
| `Badge/Badge Extra Small (Medium)`     | `SF Pro Rounded Medium 8/13`  | —          | **(none)**                                                                       |
| `Badge/Badge Large (Black)`            | `SF Pro Rounded Black 12/8`   | —          | **(none)**                                                                       |
| `Badge/Badge Medium (Medium)`          | `SF Pro Rounded Medium 11/13` | —          | **(none)**                                                                       |
| `Badge/Badge Small (Medium)`           | `SF Pro Rounded Medium 9/10`  | —          | **(none)**                                                                       |
| `Body/Extra Large (Regular)`           | `SF Pro Regular 19/22`        | —          | **(none)**                                                                       |
| `Body/Extra Small (Medium)`            | `SF Pro Medium 9/13`          | —          | **(none)**                                                                       |
| `Body/Large (Medium)`                  | `SF Pro Medium 17/22`         | —          | `UIFontTextStyleBody` (`UIFontWeightMedium`)                                     |
| `Body/Large (Regular)`                 | `SF Pro Regular 17/22`        | —          | `UIFontTextStyleBody`                                                            |
| `Body/Large (Semibold)`                | `SF Pro Semibold 17/22`       | —          | `UIFontTextStyleHeadline` / `UIFontTextStyleBody` (`UIFontWeightSemibold`)       |
| `Body/Medium (Medium)`                 | `SF Pro Medium 15/20`         | —          | `UIFontTextStyleSubheadline` (`UIFontWeightMedium`)                              |
| `Body/Medium (Regular)`                | `SF Pro Regular 15/20`        | —          | `UIFontTextStyleSubheadline`                                                     |
| `Body/Medium (Semibold)`               | `SF Pro Semibold 15/20`       | —          | `UIFontTextStyleSubheadline` (`UIFontWeightSemibold`)                            |
| `Body/Small (Medium)`                  | `SF Pro Text Medium 14/20`    | —          | **(none)**                                                                       |
| `Body/Small (Regular)`                 | `SF Pro Text Regular 14/20`   | —          | **(none)**                                                                       |
| `Body/Small (Rounded)`                 | `SF Pro Rounded Medium 14/20` | —          | **(none)**                                                                       |
| `Body/Small (Semibold)`                | `SF Pro Text Semibold 14/20`  | —          | **(none)**                                                                       |
| `Caption/Caption 1 (Regular)`          | `SF Pro Regular 12/16`        | —          | `UIFontTextStyleCaption1`                                                        |
| `Caption/Caption 1 (Semibold)`         | `SF Pro Semibold 12/16`       | —          | `UIFontTextStyleCaption1` (`UIFontWeightSemibold`)                               |
| `Caption/Caption 2 (Regular)`          | `SF Pro Regular 11/13`        | —          | `UIFontTextStyleCaption2`                                                        |
| `Caption/Caption 2 (Semibold)`         | `SF Pro Semibold 11/13`       | —          | `UIFontTextStyleCaption2` (`UIFontWeightSemibold`)                               |
| `Footnote/Footnote (Medium)`           | `SF Pro Medium 13/18`         | —          | `UIFontTextStyleFootnote` (`UIFontWeightMedium`)                                 |
| `Footnote/Footnote (Regular)`          | `SF Pro Regular 13/18`        | —          | `UIFontTextStyleFootnote`                                                        |
| `Footnote/Footnote (Semibold)`         | `SF Pro Semibold 13/18`       | —          | `UIFontTextStyleFootnote` (`UIFontWeightSemibold`)                               |
| `Headline/Headline (Medium)`           | `SF Pro Medium 17/22`         | —          | `UIFontTextStyleHeadline` (`UIFontWeightMedium`)                                 |
| `Headline/Headline (Semibold)`         | `SF Pro Semibold 17/22`       | —          | `UIFontTextStyleHeadline`                                                        |
| `Subhead/Subhead (Regular)`            | `SF Pro Regular 15/20`        | —          | `UIFontTextStyleSubheadline`                                                     |
| `Subhead/Subhead (Semibold)`           | `SF Pro Semibold 15/20`       | —          | `UIFontTextStyleSubheadline` (`UIFontWeightSemibold`)                            |
| `Subhead/Subhead 2 (Regular)`          | `SF Pro Regular 15/18`        | —          | `UIFontTextStyleSubheadline`                                                     |
| `Subhead/Subhead 2 (Semibold)`         | `SF Pro Semibold 15/18`       | —          | `UIFontTextStyleSubheadline` (`UIFontWeightSemibold`)                            |
| `Symbols/Extra Extra Small (Semibold)` | `SF Pro Semibold 11/16`       | —          | **(none)**                                                                       |
| `Symbols/Extra Large (Regular)`        | `SF Pro Regular 40/22`        | —          | **(none)**                                                                       |
| `Symbols/Extra Small (Medium)`         | `SF Pro Medium 14/22`         | —          | `kSymbolDownloadSmallInfobarPointSize` (`13pt`)                                  |
| `Symbols/Extra Small (Semibold)`       | `SF Pro Semibold 14/22`       | —          | **(none)**                                                                       |
| `Symbols/Large (Medium)`               | `SF Pro Medium 26/22`         | —          | **(none)**                                                                       |
| `Symbols/Large (Regular)`              | `SF Pro Regular 26/22`        | —          | **(none)**                                                                       |
| `Symbols/Medium (Medium)`              | `SF Pro Medium 22/20`         | —          | `kCloudSlashSymbolPointSize` (`20pt`)                                            |
| `Symbols/Small (Medium)`               | `SF Pro Medium 19/22`         | —          | `kSymbolActionPointSize` (`18pt`) / `kSettingsRootSymbolImagePointSize` (`18pt`) |
| `Symbols/Small (Regular)`              | `SF Pro Regular 19/22`        | —          | `kSymbolActionPointSize` (`18pt`) / `kSymbolAccessoryPointSize` (`18pt`)         |
| `Title/Titile Large (Regular)`         | `SF Pro Regular 34/41`        | —          | `UIFontTextStyleLargeTitle`                                                      |
| `Title/Title 1 (Bold)`                 | `SF Pro Bold 28/34`           | —          | `UIFontTextStyleTitle1` (Bold via `UIFontDescriptorTraitBold`)                   |
| `Title/Title 1 (Regular)`              | `SF Pro Regular 28/34`        | —          | `UIFontTextStyleTitle1`                                                          |
| `Title/Title 2 (Bold)`                 | `SF Pro Bold 22/28`           | —          | `UIFontTextStyleTitle2` (Bold via `UIFontDescriptorTraitBold`)                   |
| `Title/Title 2 (Medium)`               | `SF Pro Medium 22/28`         | —          | `UIFontTextStyleTitle2` (`UIFontWeightMedium`)                                   |
| `Title/Title 2 (Regular)`              | `SF Pro Regular 22/28`        | —          | `UIFontTextStyleTitle2`                                                          |
| `Title/Title 3 (Bold)`                 | `SF Pro Bold 20/25`           | —          | `UIFontTextStyleTitle3` (Bold via `UIFontDescriptorTraitBold`)                   |
| `Title/Title 3 (Regular)`              | `SF Pro Regular 20/25`        | —          | `UIFontTextStyleTitle3`                                                          |
| `Title/Title Large (Bold)`             | `SF Pro Bold 34/41`           | —          | `UIFontTextStyleLargeTitle` (Bold via `UIFontDescriptorTraitBold`)               |

### Effect Styles

| Figma Variable Name                 | Light Value                                             | Dark Value | Bling (iOS) Equivalent                          |
| :---------------------------------- | :------------------------------------------------------ | :--------- | :---------------------------------------------- |
| `Elevation/Elevation +1`            | `#3c3c433d 0px 1px 2px 0px; #3c3c4326 0px 1px 3px 1px`  | —          | **(none)**                                      |
| `Elevation/Elevation +10`           | `#00000040 0px 3px 31px 0px`                            | —          | **(none)**                                      |
| `Elevation/Elevation +11`           | `#00000040 0px 5px 5px 0px`                             | —          | **(none)**                                      |
| `Elevation/Elevation +12`           | `#00000014 0px 4px 8px 3px`                             | —          | **(none)**                                      |
| `Elevation/Elevation +13`           | `#1f1f1f1f 0px 4px 12px 0px`                            | —          | **(none)**                                      |
| `Elevation/Elevation +14`           | `#00000012 0px 6px 6px 0px`                             | —          | **(none)**                                      |
| `Elevation/Elevation +15`           | `#f9f9f9 0px 0.5px 0px 0px`                             | —          | **(none)**                                      |
| `Elevation/Elevation +16`           | `#00000040 0px 1px 3px 0px`                             | —          | **(none)**                                      |
| `Elevation/Elevation +17`           | `#00000014 0px 2px 16px 0px`                            | —          | **(none)**                                      |
| `Elevation/Elevation +18`           | `#0000000f 0px 2px 20px 0px`                            | —          | **(none)**                                      |
| `Elevation/Elevation +19`           | `#0000002e 0px 15px 75px 0px`                           | —          | **(none)**                                      |
| `Elevation/Elevation +2`            | `#3c3c433d 0px 1px 2px 0px; #3c3c4326 0px 2px 6px 2px`  | —          | **(none)**                                      |
| `Elevation/Elevation +20`           | `#0000001f 0px 0px 31px 0px`                            | —          | **(none)**                                      |
| `Elevation/Elevation +3`            | `#3c3c4326 0px 4px 8px 3px; #3c3c433d 0px 1px 3px 0px`  | —          | **(none)**                                      |
| `Elevation/Elevation +4`            | `#3c3c4326 0px 6px 10px 4px; #3c3c433d 0px 2px 3px 0px` | —          | **(none)**                                      |
| `Elevation/Elevation +5`            | `#3c3c433d 0px 8px 12px 6px; #3c3c433d 0px 4px 4px 0px` | —          | **(none)**                                      |
| `Elevation/Elevation +6`            | `#00000014 0px 3px 1px 0px; #3c3c4326 0px 3px 8px 0px`  | —          | **(none)**                                      |
| `Elevation/Elevation +7`            | `#0000004d 0px 10px 100px 0px; BACKGROUND_BLUR 130px`   | —          | **(none)**                                      |
| `Elevation/Elevation +8`            | `#00000033 0px 0px 32px 0px`                            | —          | **(none)**                                      |
| `Elevation/Elevation +9`            | `#00000026 0px 1px 4px 0px`                             | —          | **(none)**                                      |
| `Elevation/Elevation Icon shadow`   | `#0000001a 0px 1px 3px 0px`                             | —          | **(none)**                                      |
| `Elevation/Elevation keyboard bar`  | `#00000012 0px 0px 32px 0px`                            | —          | **(none)**                                      |
| `Glass/Clear/Dark`                  | `GLASS 5px`                                             | —          | `UIGlassEffect` (iOS 26+ Liquid Glass, clear)   |
| `Glass/Clear/Light`                 | `GLASS 5px`                                             | —          | `UIGlassEffect` (iOS 26+ Liquid Glass, clear)   |
| `Glass/Regular/Dark`                | `GLASS 20px`                                            | —          | `UIGlassEffect` (iOS 26+ Liquid Glass, regular) |
| `Glass/Regular/Light`               | `GLASS 20px`                                            | —          | `UIGlassEffect` (iOS 26+ Liquid Glass, regular) |
| `Material Blurs/Chrome Material`    | `BACKGROUND_BLUR 56px`                                  | —          | `UIBlurEffectStyleSystemChromeMaterial`         |
| `Material Blurs/Regular Material`   | `BACKGROUND_BLUR 104px`                                 | —          | `UIBlurEffectStyleSystemMaterial`               |
| `Material Blurs/Thick Material`     | `BACKGROUND_BLUR 104px`                                 | —          | `UIBlurEffectStyleSystemThickMaterial`          |
| `Material Blurs/Thin Material`      | `BACKGROUND_BLUR 104px`                                 | —          | `UIBlurEffectStyleSystemThinMaterial`           |
| `Material Blurs/Ultrathin Material` | `BACKGROUND_BLUR 104px`                                 | —          | `UIBlurEffectStyleSystemUltraThinMaterial`      |

### Paint Styles

| Figma Variable Name                                                 | Light Value                                                                 | Dark Value | Bling (iOS) Equivalent                                                    |
| :------------------------------------------------------------------ | :-------------------------------------------------------------------------- | :--------- | :------------------------------------------------------------------------ |
| `bling/sys/materials/components/keyboards/dark/accent-blue`         | `#0091ff`                                                                   | —          | **(none)**                                                                |
| `bling/sys/materials/components/keyboards/dark/accent-white`        | `#ffffff`                                                                   | —          | **(none)**                                                                |
| `bling/sys/materials/components/keyboards/dark/fill`                | `#2c2c2e (LINEAR_DODGE)`                                                    | —          | **(none)**                                                                |
| `bling/sys/materials/components/keyboards/dark/primary`             | `#a6a6a6 (LINEAR_DODGE)`                                                    | —          | **(none)**                                                                |
| `bling/sys/materials/components/keyboards/dark/secondary`           | `#4d4d4d (LINEAR_DODGE)`                                                    | —          | **(none)**                                                                |
| `bling/sys/materials/components/keyboards/dark/vibrant-primary`     | `#ffffff`                                                                   | —          | **(none)**                                                                |
| `bling/sys/materials/components/keyboards/dark/vibrant-quaternary`  | `#ffffffab`                                                                 | —          | **(none)**                                                                |
| `bling/sys/materials/components/keyboards/dark/vibrant-secondary`   | `#999999 (LINEAR_DODGE)`                                                    | —          | **(none)**                                                                |
| `bling/sys/materials/components/keyboards/dark/vibrant-tertiary`    | `#404040 (LINEAR_DODGE)`                                                    | —          | **(none)**                                                                |
| `bling/sys/materials/components/keyboards/light/accent-blue`        | `#0088ff`                                                                   | —          | **(none)**                                                                |
| `bling/sys/materials/components/keyboards/light/accent-white`       | `#ffffff`                                                                   | —          | **(none)**                                                                |
| `bling/sys/materials/components/keyboards/light/fill`               | `#595959 (LINEAR_DODGE)`                                                    | —          | **(none)**                                                                |
| `bling/sys/materials/components/keyboards/light/primary`            | `#141414 (LINEAR_BURN)`                                                     | —          | **(none)**                                                                |
| `bling/sys/materials/components/keyboards/light/secondary`          | `#b3b3b3`                                                                   | —          | **(none)**                                                                |
| `bling/sys/materials/components/keyboards/light/vibrant-primary`    | `#333333 (LINEAR_BURN)`                                                     | —          | **(none)**                                                                |
| `bling/sys/materials/components/keyboards/light/vibrant-quaternary` | `#222b59a1`                                                                 | —          | **(none)**                                                                |
| `bling/sys/materials/components/keyboards/light/vibrant-secondary`  | `#999999`                                                                   | —          | **(none)**                                                                |
| `bling/sys/materials/components/keyboards/light/vibrant-tertiary`   | `#bfbfbf`                                                                   | —          | **(none)**                                                                |
| `bling/sys/materials/components/status-bar/menu-item/selected-bg`   | `#7f92a3 (SCREEN)`                                                          | —          | **(none)**                                                                |
| `bling/sys/materials/liquid-glass/dark/clear`                       | `#ffffff12 (SCREEN)`                                                        | —          | `UIGlassEffect` / `glassButtonConfiguration` (clear)                      |
| `bling/sys/materials/liquid-glass/dark/clear-s`                     | `#cccccc80 (COLOR_BURN); #00000099; #ffffff0f (LINEAR_BURN)`                | —          | `UIGlassEffect` / `glassButtonConfiguration` (clear)                      |
| `bling/sys/materials/liquid-glass/dark/primary-blue`                | `#ffffff80; #ffffff (SATURATION); #999999 (OVERLAY); #299fff (OVERLAY)`     | —          | `UIGlassEffect` / `prominentGlassButtonConfiguration` tinted `kBlueColor` |
| `bling/sys/materials/liquid-glass/dark/red`                         | `#ffffff80; #ffffff (SATURATION); #999999 (OVERLAY); #ff4245 (OVERLAY)`     | —          | `UIGlassEffect` / `prominentGlassButtonConfiguration` tinted `kRedColor`  |
| `bling/sys/materials/liquid-glass/dark/regular`                     | `#cccccc (COLOR_BURN); #00000099; #ffffff0f`                                | —          | `UIGlassEffect` (regular)                                                 |
| `bling/sys/materials/liquid-glass/dark/shadow-m`                    | `#0000001a (HARD_LIGHT)`                                                    | —          | **(none)**                                                                |
| `bling/sys/materials/liquid-glass/dark/shadow-s`                    | `#ffffff0d (HARD_LIGHT)`                                                    | —          | **(none)**                                                                |
| `bling/sys/materials/liquid-glass/light/clear`                      | `#ffffff12 (SCREEN)`                                                        | —          | `UIGlassEffect` / `glassButtonConfiguration` (clear)                      |
| `bling/sys/materials/liquid-glass/light/clear-s`                    | `#333333 (COLOR_DODGE); #ffffff80; #f7f7f780 (LINEAR_BURN)`                 | —          | `UIGlassEffect` / `glassButtonConfiguration` (clear)                      |
| `bling/sys/materials/liquid-glass/light/primary-blue`               | `#ffffff80; #ffffff (SATURATION); #999999 (OVERLAY); #0077ff (LINEAR_BURN)` | —          | `UIGlassEffect` / `prominentGlassButtonConfiguration` tinted `kBlueColor` |
| `bling/sys/materials/liquid-glass/light/red`                        | `#ffffff80; #ffffff (SATURATION); #999999 (OVERLAY); #ff0000 (LINEAR_BURN)` | —          | `UIGlassEffect` / `prominentGlassButtonConfiguration` tinted `kRedColor`  |
| `bling/sys/materials/liquid-glass/light/regular`                    | `#262626 (COLOR_DODGE); #f5f5f599`                                          | —          | `UIGlassEffect` (regular)                                                 |
| `bling/sys/materials/liquid-glass/light/shadow-m`                   | `#00000014 (HARD_LIGHT)`                                                    | —          | **(none)**                                                                |
| `bling/sys/materials/liquid-glass/light/shadow-s`                   | `#0000003d (HARD_LIGHT)`                                                    | —          | **(none)**                                                                |
| `bling/sys/materials/standard/Light/chrome`                         | `#ffffffbf (HARD_LIGHT)`                                                    | —          | `UIBlurEffectStyleSystemChromeMaterialLight`                              |
| `bling/sys/materials/standard/Light/chrome-inverse`                 | `#ffffffbf (HARD_LIGHT)`                                                    | —          | **(none)**                                                                |
| `bling/sys/materials/standard/Light/regular`                        | `#ffffff40 (LINEAR_DODGE); #ffffff99 (COLOR_DODGE)`                         | —          | `UIBlurEffectStyleSystemMaterialLight`                                    |
| `bling/sys/materials/standard/Light/thick`                          | `#ffffff57 (LINEAR_DODGE); #ffffffd6 (COLOR_DODGE)`                         | —          | `UIBlurEffectStyleSystemThickMaterialLight`                               |
| `bling/sys/materials/standard/Light/thin`                           | `#ffffff0d; #ffffff66 (COLOR_DODGE)`                                        | —          | `UIBlurEffectStyleSystemThinMaterialLight`                                |
| `bling/sys/materials/standard/Light/ultrathin`                      | `#ffffff12; #ffffff08 (COLOR_DODGE)`                                        | —          | `UIBlurEffectStyleSystemUltraThinMaterialLight`                           |
| `bling/sys/materials/standard/dark/chrome`                          | `#1c1c1ce5; #7c7c7c (OVERLAY)`                                              | —          | `UIBlurEffectStyleSystemChromeMaterialDark`                               |
| `bling/sys/materials/standard/dark/chrome-inverse`                  | `#1c1c1cb2; #7c7c7c (OVERLAY)`                                              | —          | **(none)**                                                                |
| `bling/sys/materials/standard/dark/regular`                         | `#00000069`                                                                 | —          | `UIBlurEffectStyleSystemMaterialDark`                                     |
| `bling/sys/materials/standard/dark/thick`                           | `#00000099`                                                                 | —          | `UIBlurEffectStyleSystemThickMaterialDark`                                |
| `bling/sys/materials/standard/dark/thin`                            | `#00000042`                                                                 | —          | `UIBlurEffectStyleSystemThinMaterialDark`                                 |
| `bling/sys/materials/standard/dark/ultrathin`                       | `#00000008`                                                                 | —          | `UIBlurEffectStyleSystemUltraThinMaterialDark`                            |

______________________________________________________________________

## Token Resolution Pipelines

```mermaid
flowchart TD
    FigmaToken["Figma Design Token<br/>(e.g., bling/sys/background/default/primary)"]

    subgraph BlingObjC ["Bling Objective-C (UIKit)"]
        ColorName["semantic_color_names.h<br/>(e.g., kPrimaryBackgroundColor)"]
        AssetCatalog["Assets.xcassets/*.colorset<br/>[UIColor colorNamed:...]"]
    end

    subgraph BlingSwiftUI ["Bling SwiftUI"]
        SwiftExt["Color+Chrome.swift<br/>(e.g., Color.primaryBackground)"]
    end

    subgraph BlingUIKit ["UIKit Dynamic Type & Materials"]
        UIKitAPI["UIFontTextStyle* / UIBlurEffectStyle*<br/>/ UIGlassEffect (iOS 26+)"]
    end

    FigmaToken --> ColorName --> AssetCatalog
    FigmaToken --> SwiftExt --> AssetCatalog
    FigmaToken --> UIKitAPI
```
