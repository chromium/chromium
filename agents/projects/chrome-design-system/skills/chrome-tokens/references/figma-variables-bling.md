# Chrome iOS (Bling) Design Kit - Variable Definitions

This document catalogs all **935 active Chrome iOS (Bling) design tokens**
defined in the
[**Chrome iOS (Bling) Design Kit**](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit)
Figma file (file key `NneDzRUl2m5Q1meE24ehqq`): **812 `bling/*` variables**
(`222` `System colors`, `303` `Reference colors`, and `287` `System styles`),
plus **47 text styles**, **31 effect styles**, and **45 paint styles**.

The variables are organized into Figma collections and variable path groups for
easy reference and implementation on iOS (Bling). See
[tokens_bling.md](./tokens_bling.md) for their Chromium iOS / UIKit / SwiftUI
equivalents and dark mode values.

> [!NOTE] Synced from the live Figma file on 2026-12-16. Scope covers all active
> `bling/*` variables and local styles. The hidden 3-variable scratch `Theme`
> collection (`Color`, `Color 2`, `Color 3`) is excluded.

- **Color values** are from the `Light` mode of the `System colors` collection
  (and single default mode of `Reference colors`), with variable aliases
  resolved.
- Figma naming quirks (such as `Title/Titile Large (Regular)` and the spaces in
  `bling/elevation/+ 15` through `bling/elevation/+ 20`) are preserved verbatim
  from the Figma file.

## Summary Table of Contents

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

______________________________________________________________________

## 1. System Colors

Variables from the `System colors` collection (`222` variables: `144`
`bling/sys/*` and `78` `bling/macro/*`).

### bling/sys/action

| Variable Name                              | Value / Definition | Preview   |
| :----------------------------------------- | :----------------- | :-------- |
| `bling/sys/action/Inverse-link`            | `#8ab4f8`          | `#8ab4f8` |
| `bling/sys/action/delete`                  | `#d93025`          | `#d93025` |
| `bling/sys/action/level-5`                 | `#9aa0a6`          | `#9aa0a6` |
| `bling/sys/action/level-6`                 | `#80868b`          | `#80868b` |
| `bling/sys/action/link`                    | `#1a73e8`          | `#1a73e8` |
| `bling/sys/action/price`                   | `#137333`          | `#137333` |
| `bling/sys/action/primary`                 | `#ffffff`          | `#ffffff` |
| `bling/sys/action/primary-high-inverse`    | `#000000`          | `#000000` |
| `bling/sys/action/primary-inverse`         | `#5f6367`          | `#5f6367` |
| `bling/sys/action/quaternary`              | `#bdc1c6`          | `#bdc1c6` |
| `bling/sys/action/quaternary-2`            | `#d9dce1`          | `#d9dce1` |
| `bling/sys/action/quaternary-low-emphasis` | `#e8eaed`          | `#e8eaed` |
| `bling/sys/action/secondary`               | `#1a73e8`          | `#1a73e8` |
| `bling/sys/action/secondary-variant`       | `#0077f7`          | `#0077f7` |
| `bling/sys/action/tertiary`                | `#1a73e8`          | `#1a73e8` |
| `bling/sys/action/white`                   | `#ffffff`          | `#ffffff` |

### bling/sys/background/color

| Variable Name                           | Value / Definition | Preview   |
| :-------------------------------------- | :----------------- | :-------- |
| `bling/sys/background/color/blue/200`   | `#aecbfa`          | `#aecbfa` |
| `bling/sys/background/color/blue/300`   | `#8ab4f8`          | `#8ab4f8` |
| `bling/sys/background/color/blue/400`   | `#669df6`          | `#669df6` |
| `bling/sys/background/color/blue/50`    | `#e8f0fe`          | `#e8f0fe` |
| `bling/sys/background/color/blue/500`   | `#4285f4`          | `#4285f4` |
| `bling/sys/background/color/blue/600`   | `#1a73e8`          | `#1a73e8` |
| `bling/sys/background/color/blue/700`   | `#1967d2`          | `#1967d2` |
| `bling/sys/background/color/blue/800`   | `#185abc`          | `#185abc` |
| `bling/sys/background/color/blue/900`   | `#174ea6`          | `#174ea6` |
| `bling/sys/background/color/green/100`  | `#ceead6`          | `#ceead6` |
| `bling/sys/background/color/green/200`  | `#a8dab5`          | `#a8dab5` |
| `bling/sys/background/color/green/300`  | `#81c995`          | `#81c995` |
| `bling/sys/background/color/green/400`  | `#5bb974`          | `#5bb974` |
| `bling/sys/background/color/green/50`   | `#e6f4ea`          | `#e6f4ea` |
| `bling/sys/background/color/green/500`  | `#34a853`          | `#34a853` |
| `bling/sys/background/color/green/600`  | `#1e8e3e`          | `#1e8e3e` |
| `bling/sys/background/color/green/700`  | `#188038`          | `#188038` |
| `bling/sys/background/color/green/800`  | `#137333`          | `#137333` |
| `bling/sys/background/color/green/900`  | `#0d652d`          | `#0d652d` |
| `bling/sys/background/color/grey/100`   | `#f2f2f6`          | `#f2f2f6` |
| `bling/sys/background/color/grey/300`   | `#e5e5ea`          | `#e5e5ea` |
| `bling/sys/background/color/grey/400`   | `#c7c7cc`          | `#c7c7cc` |
| `bling/sys/background/color/grey/450`   | `#bdc1c6`          | `#bdc1c6` |
| `bling/sys/background/color/grey/500`   | `#9aa0a6`          | `#9aa0a6` |
| `bling/sys/background/color/orange/500` | `#fa7b17`          | `#fa7b17` |
| `bling/sys/background/color/pink/500`   | `#f439a0`          | `#f439a0` |
| `bling/sys/background/color/purple/500` | `#a142f4`          | `#a142f4` |
| `bling/sys/background/color/red/500`    | `#ea4335`          | `#ea4335` |
| `bling/sys/background/color/yellow/500` | `#fbbc04`          | `#fbbc04` |

### bling/sys/background/default

| Variable Name                                    | Value / Definition | Preview     |
| :----------------------------------------------- | :----------------- | :---------- |
| `bling/sys/background/default/Illustration`      | `#e8e9ed`          | `#e8e9ed`   |
| `bling/sys/background/default/level-5`           | `#d1d5db`          | `#d1d5db`   |
| `bling/sys/background/default/level-6`           | `#f1f3f4`          | `#f1f3f4`   |
| `bling/sys/background/default/level-7`           | `#d9dce1`          | `#d9dce1`   |
| `bling/sys/background/default/opacity`           | `#7878801f`        | `#7878801f` |
| `bling/sys/background/default/primary`           | `#ffffff`          | `#ffffff`   |
| `bling/sys/background/default/primary-emphasis`  | `#f8f9fa`          | `#f8f9fa`   |
| `bling/sys/background/default/primary-inverse`   | `#202124`          | `#202124`   |
| `bling/sys/background/default/quaternary`        | `#dde0e1`          | `#dde0e1`   |
| `bling/sys/background/default/secondary`         | `#f1f3f4`          | `#f1f3f4`   |
| `bling/sys/background/default/secondary-blurred` | `#fafafaf2`        | `#fafafaf2` |
| `bling/sys/background/default/secondary-inverse` | `#363739`          | `#363739`   |
| `bling/sys/background/default/tertiary`          | `#d9dce1`          | `#d9dce1`   |
| `bling/sys/background/default/tertiary-inverse`  | `#5f6367`          | `#5f6367`   |

### bling/sys/background/fade

| Variable Name                                       | Value / Definition | Preview     |
| :-------------------------------------------------- | :----------------- | :---------- |
| `bling/sys/background/fade/angular-end`             | `#6a717d00`        | `#6a717d00` |
| `bling/sys/background/fade/angular-start`           | `#60606799`        | `#60606799` |
| `bling/sys/background/fade/fade-1-end`              | `#ffffff`          | `#ffffff`   |
| `bling/sys/background/fade/fade-1-end-inverse`      | `#000000`          | `#000000`   |
| `bling/sys/background/fade/fade-1-start`            | `#ffffff00`        | `#ffffff00` |
| `bling/sys/background/fade/fade-1-start-inverse`    | `#00000000`        | `#00000000` |
| `bling/sys/background/fade/fade-2`                  | `#00000033`        | `#00000033` |
| `bling/sys/background/fade/fade-level-6-grouped`    | `#dadce000`        | `#dadce000` |
| `bling/sys/background/fade/fade-level-7`            | `#dadce000`        | `#dadce000` |
| `bling/sys/background/fade/fade-primary`            | `#ffffff00`        | `#ffffff00` |
| `bling/sys/background/fade/fade-primary-grouped`    | `#f1f3f400`        | `#f1f3f400` |
| `bling/sys/background/fade/fade-secondary`          | `#f1f3f400`        | `#f1f3f400` |
| `bling/sys/background/fade/fade-secondary-grouped`  | `#ffffff00`        | `#ffffff00` |
| `bling/sys/background/fade/fade-tertiary`           | `#dadce000`        | `#dadce000` |
| `bling/sys/background/fade/fade-tertiary-grouped`   | `#f1f3f400`        | `#f1f3f400` |
| `bling/sys/background/fade/keyboard-bar-fade`       | `#f1f3f4b2`        | `#f1f3f4b2` |
| `bling/sys/background/fade/keyboard-fade`           | `#1e212c1f`        | `#1e212c1f` |
| `bling/sys/background/fade/omnibox-fade-end`        | `#51679429`        | `#51679429` |
| `bling/sys/background/fade/omnibox-fade-start`      | `#15367929`        | `#15367929` |
| `bling/sys/background/fade/search-tint`             | `#ffffff99`        | `#ffffff99` |
| `bling/sys/background/fade/tabstrip-incognito-fade` | `#35373900`        | `#35373900` |

### bling/sys/background/grouped

| Variable Name                                   | Value / Definition | Preview   |
| :---------------------------------------------- | :----------------- | :-------- |
| `bling/sys/background/grouped/level-5`          | `#d9dce1`          | `#d9dce1` |
| `bling/sys/background/grouped/level-6`          | `#d9dce1`          | `#d9dce1` |
| `bling/sys/background/grouped/level-7`          | `#e8eaed`          | `#e8eaed` |
| `bling/sys/background/grouped/level-8`          | `#c7c7c7`          | `#c7c7c7` |
| `bling/sys/background/grouped/primary`          | `#f1f3f4`          | `#f1f3f4` |
| `bling/sys/background/grouped/primary-elevated` | `#ffffff`          | `#ffffff` |
| `bling/sys/background/grouped/quaternary`       | `#ffffff`          | `#ffffff` |
| `bling/sys/background/grouped/secondary`        | `#ffffff`          | `#ffffff` |
| `bling/sys/background/grouped/tertiary`         | `#e8eaed`          | `#e8eaed` |

### bling/sys/background/iOS-system

| Variable Name                            | Value / Definition | Preview   |
| :--------------------------------------- | :----------------- | :-------- |
| `bling/sys/background/iOS-system/blue`   | `#0088ff`          | `#0088ff` |
| `bling/sys/background/iOS-system/blue-2` | `#0088ff`          | `#0088ff` |
| `bling/sys/background/iOS-system/blue-3` | `#0077f7`          | `#0077f7` |
| `bling/sys/background/iOS-system/green`  | `#34c759`          | `#34c759` |
| `bling/sys/background/iOS-system/orange` | `#ff9500`          | `#ff9500` |
| `bling/sys/background/iOS-system/red`    | `#ff383c`          | `#ff383c` |
| `bling/sys/background/iOS-system/red-2`  | `#ff0000`          | `#ff0000` |
| `bling/sys/background/iOS-system/yellow` | `#ffcc00`          | `#ffcc00` |

### bling/sys/background/state

| Variable Name                                   | Value / Definition | Preview     |
| :---------------------------------------------- | :----------------- | :---------- |
| `bling/sys/background/state/disabled`           | `#e8eaed`          | `#e8eaed`   |
| `bling/sys/background/state/disabled-container` | `#1f1f1f1f`        | `#1f1f1f1f` |
| `bling/sys/background/state/grouped-selected`   | `#d9e6f4`          | `#d9e6f4`   |
| `bling/sys/background/state/on-disabled`        | `#1f1f1f61`        | `#1f1f1f61` |
| `bling/sys/background/state/selected`           | `#f2f6ff`          | `#f2f6ff`   |

### bling/sys/fills

| Variable Name                | Value / Definition | Preview     |
| :--------------------------- | :----------------- | :---------- |
| `bling/sys/fills/primary`    | `#78787833`        | `#78787833` |
| `bling/sys/fills/quaternary` | `#74748014`        | `#74748014` |
| `bling/sys/fills/secondary`  | `#78788029`        | `#78788029` |
| `bling/sys/fills/tertiary`   | `#7676801f`        | `#7676801f` |

### bling/sys/fills_vibrant

| Variable Name                        | Value / Definition | Preview   |
| :----------------------------------- | :----------------- | :-------- |
| `bling/sys/fills_vibrant/primary`    | `#cccccc`          | `#cccccc` |
| `bling/sys/fills_vibrant/quaternary` | `#ececec`          | `#ececec` |
| `bling/sys/fills_vibrant/secondary`  | `#e0e0e0`          | `#e0e0e0` |
| `bling/sys/fills_vibrant/switch`     | `#c5c5c7`          | `#c5c5c7` |
| `bling/sys/fills_vibrant/tertiary`   | `#ececec`          | `#ececec` |

### bling/sys/material string

| Variable Name                    | Value / Definition | Preview |
| :------------------------------- | :----------------- | :------ |
| `bling/sys/material string/mode` | `Light`            | —       |

### bling/sys/outline

| Variable Name                               | Value / Definition | Preview     |
| :------------------------------------------ | :----------------- | :---------- |
| `bling/sys/outline/card-separator`          | `#9aa0a6`          | `#9aa0a6`   |
| `bling/sys/outline/large-separator`         | `#00000014`        | `#00000014` |
| `bling/sys/outline/outline-active-pin-pad`  | `#0b57d0`          | `#0b57d0`   |
| `bling/sys/outline/outline-default-pin-pad` | `#c7c7c7`          | `#c7c7c7`   |
| `bling/sys/outline/separator-vibrant`       | `#e6e6e6`          | `#e6e6e6`   |
| `bling/sys/outline/small-separator`         | `#8080808c`        | `#8080808c` |

### bling/sys/overlays

| Variable Name                     | Value / Definition | Preview     |
| :-------------------------------- | :----------------- | :---------- |
| `bling/sys/overlays/scrim`        | `#00000033`        | `#00000033` |
| `bling/sys/overlays/scrim-alerts` | `#29293a3b`        | `#29293a3b` |

### bling/sys/state

| Variable Name              | Value / Definition | Preview   |
| :------------------------- | :----------------- | :-------- |
| `bling/sys/state/disabled` | `#9aa0a6`          | `#9aa0a6` |
| `bling/sys/state/inactive` | `#80868b`          | `#80868b` |

### bling/sys/text

| Variable Name                      | Value / Definition | Preview     |
| :--------------------------------- | :----------------- | :---------- |
| `bling/sys/text/error`             | `#c5221f`          | `#c5221f`   |
| `bling/sys/text/level-5`           | `#3a3b3d`          | `#3a3b3d`   |
| `bling/sys/text/level-6`           | `#0d0d0f96`        | `#0d0d0f96` |
| `bling/sys/text/level-7`           | `#ffffff`          | `#ffffff`   |
| `bling/sys/text/level-8`           | `#7c7e82`          | `#7c7e82`   |
| `bling/sys/text/primary`           | `#000000`          | `#000000`   |
| `bling/sys/text/primary-inverse`   | `#ffffff`          | `#ffffff`   |
| `bling/sys/text/primary-low`       | `#5f6367`          | `#5f6367`   |
| `bling/sys/text/quaternary`        | `#3c3c433d`        | `#3c3c433d` |
| `bling/sys/text/secondary`         | `#0d0d0fa8`        | `#0d0d0fa8` |
| `bling/sys/text/secondary-inverse` | `#ebebf599`        | `#ebebf599` |
| `bling/sys/text/tertiary`          | `#3c3c4399`        | `#3c3c4399` |
| `bling/sys/text/white`             | `#ffffff`          | `#ffffff`   |

### bling/sys/vibrant

| Variable Name                  | Value / Definition | Preview   |
| :----------------------------- | :----------------- | :-------- |
| `bling/sys/vibrant/primary`    | `#333333`          | `#333333` |
| `bling/sys/vibrant/quaternary` | `#d9d9d9`          | `#d9d9d9` |
| `bling/sys/vibrant/secondary`  | `#999999`          | `#999999` |
| `bling/sys/vibrant/tertiary`   | `#bfbfbf`          | `#bfbfbf` |

### bling/sys/vibrant-controls

| Variable Name                           | Value / Definition | Preview   |
| :-------------------------------------- | :----------------- | :-------- |
| `bling/sys/vibrant-controls/primary`    | `#404040`          | `#404040` |
| `bling/sys/vibrant-controls/quaternary` | `#1c1c1e`          | `#1c1c1e` |
| `bling/sys/vibrant-controls/secondary`  | `#8c8c8c`          | `#8c8c8c` |
| `bling/sys/vibrant-controls/tertiary`   | `#d9d9d9`          | `#d9d9d9` |

### bling/macro/FAB

| Variable Name                                           | Value / Definition | Preview   |
| :------------------------------------------------------ | :----------------- | :-------- |
| `bling/macro/FAB/FAB-destructive-disabled-label`        | `#d5d5d5`          | `#d5d5d5` |
| `bling/macro/FAB/FAB-destructive-enabled-label`         | `#fb3438`          | `#fb3438` |
| `bling/macro/FAB/FAB-destructive-tinted-disabled-label` | `#920000`          | `#920000` |
| `bling/macro/FAB/FAB-primary-disabled-label`            | `#000040`          | `#000040` |
| `bling/macro/FAB/FAB-primary-enabled-label`             | `#00eeff`          | `#00eeff` |
| `bling/macro/FAB/FAB-secondary-disabled-label`          | `#d5d5d5`          | `#d5d5d5` |
| `bling/macro/FAB/FAB-tertiary-disabled-label`           | `#d5d5d5`          | `#d5d5d5` |

### bling/macro/IPH

| Variable Name              | Value / Definition | Preview   |
| :------------------------- | :----------------- | :-------- |
| `bling/macro/IPH/IPH-text` | `#ffffff`          | `#ffffff` |

### bling/macro/NTP

| Variable Name                            | Value / Definition | Preview   |
| :--------------------------------------- | :----------------- | :-------- |
| `bling/macro/NTP/mvt-tiles-bg`           | `#e8f0fe`          | `#e8f0fe` |
| `bling/macro/NTP/ntp-tiles-bg`           | `#d5def2`          | `#d5def2` |
| `bling/macro/NTP/quick-action-bg-button` | `#d5def2`          | `#d5def2` |
| `bling/macro/NTP/sign-in-bg-button`      | `#ffffff`          | `#ffffff` |

### bling/macro/buttons

| Variable Name                                             | Value / Definition | Preview   |
| :-------------------------------------------------------- | :----------------- | :-------- |
| `bling/macro/buttons/buttons-confirm-destructive-bg`      | `#ffd0ce`          | `#ffd0ce` |
| `bling/macro/buttons/buttons-confirm-destructive-label`   | `#ff090b`          | `#ff090b` |
| `bling/macro/buttons/buttons-confirm-primary-bg`          | `#d6e9ff`          | `#d6e9ff` |
| `bling/macro/buttons/buttons-confirm-primary-label`       | `#0072ff`          | `#0072ff` |
| `bling/macro/buttons/buttons-destructive-enabled-label`   | `#ffffff`          | `#ffffff` |
| `bling/macro/buttons/buttons-destructive-secondary-label` | `#fb0000`          | `#fb0000` |
| `bling/macro/buttons/buttons-loading-bg`                  | `#dde0e3`          | `#dde0e3` |
| `bling/macro/buttons/buttons-loading-label`               | `#ffffff`          | `#ffffff` |

### bling/macro/buttons-small

| Variable Name                                                        | Value / Definition | Preview   |
| :------------------------------------------------------------------- | :----------------- | :-------- |
| `bling/macro/buttons-small/buttons-small-destructive-disabled-label` | `#ececec`          | `#ececec` |
| `bling/macro/buttons-small/buttons-small-destructive-enabled-label`  | `#fb0000`          | `#fb0000` |
| `bling/macro/buttons-small/buttons-small-primary-disabled-label`     | `#ecf5ff`          | `#ecf5ff` |
| `bling/macro/buttons-small/buttons-small-primary-enabled-label`      | `#00eeff`          | `#00eeff` |
| `bling/macro/buttons-small/buttons-small-secondary-disabled-label`   | `#e5e5e5`          | `#e5e5e5` |

### bling/macro/list-item

| Variable Name                         | Value / Definition | Preview   |
| :------------------------------------ | :----------------- | :-------- |
| `bling/macro/list-item/settings-item` | `#bd2dff`          | `#bd2dff` |

### bling/macro/magic-stack

| Variable Name                                   | Value / Definition | Preview   |
| :---------------------------------------------- | :----------------- | :-------- |
| `bling/macro/magic-stack/magic-stack-checkmark` | `#00ae36`          | `#00ae36` |
| `bling/macro/magic-stack/magic-stack-icon-bg`   | `#0088ff`          | `#0088ff` |

### bling/macro/message

| Variable Name                         | Value / Definition | Preview   |
| :------------------------------------ | :----------------- | :-------- |
| `bling/macro/message/message-icon-bg` | `#e8f0fe`          | `#e8f0fe` |

### bling/macro/navigation-bar

| Variable Name                                   | Value / Definition | Preview   |
| :---------------------------------------------- | :----------------- | :-------- |
| `bling/macro/navigation-bar/card-top-container` | `#d4d6d7`          | `#d4d6d7` |
| `bling/macro/navigation-bar/scrim`              | `#bcc3cd`          | `#bcc3cd` |

### bling/macro/sheets

| Variable Name                            | Value / Definition | Preview     |
| :--------------------------------------- | :----------------- | :---------- |
| `bling/macro/sheets/glass-half-sheet-bg` | `#3c404366`        | `#3c404366` |

### bling/macro/tab

| Variable Name                                  | Value / Definition | Preview     |
| :--------------------------------------------- | :----------------- | :---------- |
| `bling/macro/tab/tab-favicon`                  | `#bbc0c7`          | `#bbc0c7`   |
| `bling/macro/tab/tab-favicon-bg`               | `#ffffff66`        | `#ffffff66` |
| `bling/macro/tab/tab-overflow-bg`              | `#ffffff`          | `#ffffff`   |
| `bling/macro/tab/tab-selected`                 | `#2ea2ff`          | `#2ea2ff`   |
| `bling/macro/tab/tg-bg-blue`                   | `#e7f2fe`          | `#e7f2fe`   |
| `bling/macro/tab/tg-bg-blue-fade-0%`           | `#e7f2fe00`        | `#e7f2fe00` |
| `bling/macro/tab/tg-bg-green`                  | `#def7db`          | `#def7db`   |
| `bling/macro/tab/tg-bg-green-fade-0%`          | `#def7db00`        | `#def7db00` |
| `bling/macro/tab/tg-bg-orange`                 | `#fef2ba`          | `#fef2ba`   |
| `bling/macro/tab/tg-bg-orange-fade-0%`         | `#fef2ba00`        | `#fef2ba00` |
| `bling/macro/tab/tg-bg-teal`                   | `#d9f6fe`          | `#d9f6fe`   |
| `bling/macro/tab/tg-bg-teal-fade-0%`           | `#d9f6fe00`        | `#d9f6fe00` |
| `bling/macro/tab/tg-cell-bg-blue`              | `#d1e4fd`          | `#d1e4fd`   |
| `bling/macro/tab/tg-cell-bg-green`             | `#c0eebf`          | `#c0eebf`   |
| `bling/macro/tab/tg-cell-bg-orange`            | `#fee089`          | `#fee089`   |
| `bling/macro/tab/tg-cell-bg-teal`              | `#afecfd`          | `#afecfd`   |
| `bling/macro/tab/tg-ghost-shapes-blue`         | `#b7d3fc`          | `#b7d3fc`   |
| `bling/macro/tab/tg-ghost-shapes-blue-alpha`   | `#7aacf94d`        | `#7aacf94d` |
| `bling/macro/tab/tg-ghost-shapes-green`        | `#9de0a7`          | `#9de0a7`   |
| `bling/macro/tab/tg-ghost-shapes-green-alpha`  | `#4dc06f4d`        | `#4dc06f4d` |
| `bling/macro/tab/tg-ghost-shapes-orange`       | `#f9cb6f`          | `#f9cb6f`   |
| `bling/macro/tab/tg-ghost-shapes-orange-alpha` | `#ec99324d`        | `#ec99324d` |
| `bling/macro/tab/tg-ghost-shapes-teal`         | `#6cd3f1`          | `#6cd3f1`   |
| `bling/macro/tab/tg-ghost-shapes-teal-alpha`   | `#28bae680`        | `#28bae680` |
| `bling/macro/tab/tg-icon-blue`                 | `#7aacf9`          | `#7aacf9`   |
| `bling/macro/tab/tg-icon-green`                | `#4dc06f`          | `#4dc06f`   |
| `bling/macro/tab/tg-icon-orange`               | `#ec9932`          | `#ec9932`   |
| `bling/macro/tab/tg-icon-teal`                 | `#28bae6`          | `#28bae6`   |
| `bling/macro/tab/tg-selected-blue`             | `#7aacf9`          | `#7aacf9`   |
| `bling/macro/tab/tg-selected-green`            | `#4dc06f`          | `#4dc06f`   |
| `bling/macro/tab/tg-selected-orange`           | `#ec9932`          | `#ec9932`   |
| `bling/macro/tab/tg-selected-teal`             | `#28bae6`          | `#28bae6`   |

### bling/macro/tab-strip

| Variable Name                                      | Value / Definition | Preview     |
| :------------------------------------------------- | :----------------- | :---------- |
| `bling/macro/tab-strip/tab-strip-hovered`          | `#ffffff`          | `#ffffff`   |
| `bling/macro/tab-strip/tab-strip-icon-selected`    | `#5f6367`          | `#5f6367`   |
| `bling/macro/tab-strip/tab-strip-label-unselected` | `#0d0d0fa8`        | `#0d0d0fa8` |
| `bling/macro/tab-strip/tab-strip-tg-blue`          | `#3376e3`          | `#3376e3`   |
| `bling/macro/tab-strip/tab-strip-tg-green`         | `#3d7d3e`          | `#3d7d3e`   |
| `bling/macro/tab-strip/tab-strip-tg-grey`          | `#5d6269`          | `#5d6269`   |
| `bling/macro/tab-strip/tab-strip-tg-orange`        | `#ed964b`          | `#ed964b`   |
| `bling/macro/tab-strip/tab-strip-tg-pink`          | `#c03983`          | `#c03983`   |
| `bling/macro/tab-strip/tab-strip-tg-purple`        | `#9553ee`          | `#9553ee`   |
| `bling/macro/tab-strip/tab-strip-tg-red`           | `#c9442e`          | `#c9442e`   |
| `bling/macro/tab-strip/tab-strip-tg-teal`          | `#337982`          | `#337982`   |
| `bling/macro/tab-strip/tab-strip-tg-yellow`        | `#efae32`          | `#efae32`   |

### bling/macro/widget

| Variable Name                        | Value / Definition | Preview   |
| :----------------------------------- | :----------------- | :-------- |
| `bling/macro/widget/widget-icons`    | `#5d636a`          | `#5d636a` |
| `bling/macro/widget/widget-input-bg` | `#f1f2f3`          | `#f1f2f3` |
| `bling/macro/widget/widget-text`     | `#5d636a`          | `#5d636a` |

______________________________________________________________________

## 2. Reference Colors and Elevation

Variables from the `Reference colors` collection (`285` `bling/ref/color/*`
palette colors and `18` `bling/ref/elevation/*` shadow dimension primitives).

### bling/ref/color/TG

| Variable Name                 | Value / Definition | Preview   |
| :---------------------------- | :----------------- | :-------- |
| `bling/ref/color/TG/blue-1`   | `#3376e3`          | `#3376e3` |
| `bling/ref/color/TG/blue-2`   | `#8ab4f8`          | `#8ab4f8` |
| `bling/ref/color/TG/green-1`  | `#3d7d3e`          | `#3d7d3e` |
| `bling/ref/color/TG/green-2`  | `#91c698`          | `#91c698` |
| `bling/ref/color/TG/grey-1`   | `#5d6269`          | `#5d6269` |
| `bling/ref/color/TG/grey-2`   | `#d9dce1`          | `#d9dce1` |
| `bling/ref/color/TG/orange-1` | `#ed964b`          | `#ed964b` |
| `bling/ref/color/TG/orange-2` | `#f1b177`          | `#f1b177` |
| `bling/ref/color/TG/pink-1`   | `#c03983`          | `#c03983` |
| `bling/ref/color/TG/pink-2`   | `#f095c9`          | `#f095c9` |
| `bling/ref/color/TG/purple-1` | `#9553ee`          | `#9553ee` |
| `bling/ref/color/TG/purple-2` | `#a47fd2`          | `#a47fd2` |
| `bling/ref/color/TG/red-1`    | `#c9442e`          | `#c9442e` |
| `bling/ref/color/TG/red-2`    | `#e59185`          | `#e59185` |
| `bling/ref/color/TG/teal-1`   | `#337982`          | `#337982` |
| `bling/ref/color/TG/teal-2`   | `#8fd7ea`          | `#8fd7ea` |
| `bling/ref/color/TG/yellow-1` | `#efae32`          | `#efae32` |
| `bling/ref/color/TG/yellow-2` | `#f8d670`          | `#f8d670` |

### bling/ref/color/fills

| Variable Name                    | Value / Definition | Preview     |
| :------------------------------- | :----------------- | :---------- |
| `bling/ref/color/fills/fill-10`  | `#78787833`        | `#78787833` |
| `bling/ref/color/fills/fill-100` | `#e0e0e0`          | `#e0e0e0`   |
| `bling/ref/color/fills/fill-105` | `#ececec`          | `#ececec`   |
| `bling/ref/color/fills/fill-110` | `#6b6c70`          | `#6b6c70`   |
| `bling/ref/color/fills/fill-115` | `#49494b`          | `#49494b`   |
| `bling/ref/color/fills/fill-120` | `#333333`          | `#333333`   |
| `bling/ref/color/fills/fill-130` | `#1f1f1f`          | `#1f1f1f`   |
| `bling/ref/color/fills/fill-140` | `#121212`          | `#121212`   |
| `bling/ref/color/fills/fill-20`  | `#7878805c`        | `#7878805c` |
| `bling/ref/color/fills/fill-30`  | `#78788029`        | `#78788029` |
| `bling/ref/color/fills/fill-40`  | `#78788052`        | `#78788052` |
| `bling/ref/color/fills/fill-50`  | `#7676801f`        | `#7676801f` |
| `bling/ref/color/fills/fill-60`  | `#7676803d`        | `#7676803d` |
| `bling/ref/color/fills/fill-70`  | `#74748014`        | `#74748014` |
| `bling/ref/color/fills/fill-80`  | `#7676802e`        | `#7676802e` |
| `bling/ref/color/fills/fill-85`  | `#787878`          | `#787878`   |
| `bling/ref/color/fills/fill-90`  | `#cccccc`          | `#cccccc`   |
| `bling/ref/color/fills/fill-95`  | `#c5c5c7`          | `#c5c5c7`   |

### bling/ref/color/iOS

| Variable Name                       | Value / Definition | Preview     |
| :---------------------------------- | :----------------- | :---------- |
| `bling/ref/color/iOS/black`         | `#000000`          | `#000000`   |
| `bling/ref/color/iOS/black-0%`      | `#00000000`        | `#00000000` |
| `bling/ref/color/iOS/black-15%`     | `#00000026`        | `#00000026` |
| `bling/ref/color/iOS/black-20%`     | `#00000033`        | `#00000033` |
| `bling/ref/color/iOS/black-25%`     | `#00000040`        | `#00000040` |
| `bling/ref/color/iOS/black-30%`     | `#0000004d`        | `#0000004d` |
| `bling/ref/color/iOS/black-4%`      | `#0000000a`        | `#0000000a` |
| `bling/ref/color/iOS/black-42%`     | `#0000006b`        | `#0000006b` |
| `bling/ref/color/iOS/black-5%`      | `#0000000d`        | `#0000000d` |
| `bling/ref/color/iOS/black-55%`     | `#0000008c`        | `#0000008c` |
| `bling/ref/color/iOS/black-67%`     | `#000000ab`        | `#000000ab` |
| `bling/ref/color/iOS/black-7%`      | `#00000012`        | `#00000012` |
| `bling/ref/color/iOS/black-8%`      | `#00000014`        | `#00000014` |
| `bling/ref/color/iOS/blue-1`        | `#0088ff`          | `#0088ff`   |
| `bling/ref/color/iOS/blue-2`        | `#0091ff`          | `#0091ff`   |
| `bling/ref/color/iOS/blue-3`        | `#7db5ff`          | `#7db5ff`   |
| `bling/ref/color/iOS/blue-4`        | `#0077f7`          | `#0077f7`   |
| `bling/ref/color/iOS/dark-blue-63%` | `#222b59a1`        | `#222b59a1` |
| `bling/ref/color/iOS/green-1`       | `#34c759`          | `#34c759`   |
| `bling/ref/color/iOS/green-2`       | `#30d158`          | `#30d158`   |
| `bling/ref/color/iOS/grey-1-34%`    | `#20212459`        | `#20212459` |
| `bling/ref/color/iOS/grey-1-95%`    | `#202124f2`        | `#202124f2` |
| `bling/ref/color/iOS/grey-10-55%`   | `#8080808c`        | `#8080808c` |
| `bling/ref/color/iOS/grey-11-16%`   | `#78788029`        | `#78788029` |
| `bling/ref/color/iOS/grey-12-12%`   | `#1f1f1f1f`        | `#1f1f1f1f` |
| `bling/ref/color/iOS/grey-12-38%`   | `#1f1f1f61`        | `#1f1f1f61` |
| `bling/ref/color/iOS/grey-13-12%`   | `#e3e3e31f`        | `#e3e3e31f` |
| `bling/ref/color/iOS/grey-13-38%`   | `#e3e3e361`        | `#e3e3e361` |
| `bling/ref/color/iOS/grey-14-92%`   | `#202020eb`        | `#202020eb` |
| `bling/ref/color/iOS/grey-15-0%`    | `#35373900`        | `#35373900` |
| `bling/ref/color/iOS/grey-16-0%`    | `#dadce000`        | `#dadce000` |
| `bling/ref/color/iOS/grey-17-0%`    | `#20212400`        | `#20212400` |
| `bling/ref/color/iOS/grey-18-50%`   | `#f7f7f780`        | `#f7f7f780` |
| `bling/ref/color/iOS/grey-19`       | `#e5e5ea`          | `#e5e5ea`   |
| `bling/ref/color/iOS/grey-2-59%`    | `#0d0d0f96`        | `#0d0d0f96` |
| `bling/ref/color/iOS/grey-2-66%`    | `#0d0d0fa8`        | `#0d0d0fa8` |
| `bling/ref/color/iOS/grey-20`       | `#2c2c2e`          | `#2c2c2e`   |
| `bling/ref/color/iOS/grey-21`       | `#c7c7cc`          | `#c7c7cc`   |
| `bling/ref/color/iOS/grey-22`       | `#48484a`          | `#48484a`   |
| `bling/ref/color/iOS/grey-23`       | `#e6e6e6`          | `#e6e6e6`   |
| `bling/ref/color/iOS/grey-24`       | `#1a1a1a`          | `#1a1a1a`   |
| `bling/ref/color/iOS/grey-25-23%`   | `#29293a3b`        | `#29293a3b` |
| `bling/ref/color/iOS/grey-26-56%`   | `#1212128f`        | `#1212128f` |
| `bling/ref/color/iOS/grey-27`       | `#595959`          | `#595959`   |
| `bling/ref/color/iOS/grey-28`       | `#141414`          | `#141414`   |
| `bling/ref/color/iOS/grey-29`       | `#b3b3b3`          | `#b3b3b3`   |
| `bling/ref/color/iOS/grey-3-35%`    | `#3c3c433d`        | `#3c3c433d` |
| `bling/ref/color/iOS/grey-3-60%`    | `#3c3c4399`        | `#3c3c4399` |
| `bling/ref/color/iOS/grey-30`       | `#a6a6a6`          | `#a6a6a6`   |
| `bling/ref/color/iOS/grey-31`       | `#4d4d4d`          | `#4d4d4d`   |
| `bling/ref/color/iOS/grey-32`       | `#454545`          | `#454545`   |
| `bling/ref/color/iOS/grey-33`       | `#999999`          | `#999999`   |
| `bling/ref/color/iOS/grey-34-70%`   | `#f1f3f4b2`        | `#f1f3f4b2` |
| `bling/ref/color/iOS/grey-35-80%`   | `#353739f2`        | `#353739f2` |
| `bling/ref/color/iOS/grey-36-12%`   | `#1e212c1f`        | `#1e212c1f` |
| `bling/ref/color/iOS/grey-37-72%`   | `#202124b8`        | `#202124b8` |
| `bling/ref/color/iOS/grey-38`       | `#e8e9ed`          | `#e8e9ed`   |
| `bling/ref/color/iOS/grey-5-60%`    | `#83838e99`        | `#83838e99` |
| `bling/ref/color/iOS/grey-6-30%`    | `#ebebf54d`        | `#ebebf54d` |
| `bling/ref/color/iOS/grey-7-60%`    | `#ebebf599`        | `#ebebf599` |
| `bling/ref/color/iOS/grey-8-95%`    | `#fafafaf2`        | `#fafafaf2` |
| `bling/ref/color/iOS/grey-9-15%`    | `#3c3c4326`        | `#3c3c4326` |
| `bling/ref/color/iOS/orange-1`      | `#ff9500`          | `#ff9500`   |
| `bling/ref/color/iOS/orange-2`      | `#ff9f0a`          | `#ff9f0a`   |
| `bling/ref/color/iOS/red-1`         | `#ff383c`          | `#ff383c`   |
| `bling/ref/color/iOS/red-2`         | `#ff4245`          | `#ff4245`   |
| `bling/ref/color/iOS/red-3`         | `#ff0000`          | `#ff0000`   |
| `bling/ref/color/iOS/red-4`         | `#ff7a78`          | `#ff7a78`   |
| `bling/ref/color/iOS/white`         | `#ffffff`          | `#ffffff`   |
| `bling/ref/color/iOS/white-0%`      | `#ffffff00`        | `#ffffff00` |
| `bling/ref/color/iOS/white-20%`     | `#ffffff33`        | `#ffffff33` |
| `bling/ref/color/iOS/white-60%`     | `#ffffff99`        | `#ffffff99` |
| `bling/ref/color/iOS/white-67%`     | `#ffffffab`        | `#ffffffab` |
| `bling/ref/color/iOS/white-7%`      | `#ffffff12`        | `#ffffff12` |
| `bling/ref/color/iOS/white-73%`     | `#ffffffab`        | `#ffffffab` |
| `bling/ref/color/iOS/yellow-1`      | `#ffcc00`          | `#ffcc00`   |
| `bling/ref/color/iOS/yellow-2`      | `#ffd60a`          | `#ffd60a`   |

### bling/ref/color/labels

| Variable Name                    | Value / Definition | Preview   |
| :------------------------------- | :----------------- | :-------- |
| `bling/ref/color/labels/label-1` | `#ffffff`          | `#ffffff` |
| `bling/ref/color/labels/label-2` | `#d9d9d9`          | `#d9d9d9` |
| `bling/ref/color/labels/label-3` | `#bfbfbf`          | `#bfbfbf` |
| `bling/ref/color/labels/label-4` | `#999999`          | `#999999` |
| `bling/ref/color/labels/label-5` | `#8c8c8c`          | `#8c8c8c` |
| `bling/ref/color/labels/label-6` | `#737373`          | `#737373` |
| `bling/ref/color/labels/label-7` | `#404040`          | `#404040` |
| `bling/ref/color/labels/label-8` | `#333333`          | `#333333` |
| `bling/ref/color/labels/label_9` | `#262626`          | `#262626` |

### bling/ref/color/materials

| Variable Name                                    | Value / Definition | Preview     |
| :----------------------------------------------- | :----------------- | :---------- |
| `bling/ref/color/materials/basic/basic-1`        | `#ffffff99`        | `#ffffff99` |
| `bling/ref/color/materials/basic/basic-10`       | `#1c1c1ce5`        | `#1c1c1ce5` |
| `bling/ref/color/materials/basic/basic-11`       | `#7c7c7c`          | `#7c7c7c`   |
| `bling/ref/color/materials/basic/basic-12`       | `#252525e5`        | `#252525e5` |
| `bling/ref/color/materials/basic/basic-13`       | `#252525d1`        | `#252525d1` |
| `bling/ref/color/materials/basic/basic-14`       | `#8c8c8c`          | `#8c8c8c`   |
| `bling/ref/color/materials/basic/basic-15`       | `#252525b2`        | `#252525b2` |
| `bling/ref/color/materials/basic/basic-16`       | `#9c9c9c`          | `#9c9c9c`   |
| `bling/ref/color/materials/basic/basic-17`       | `#2525258c`        | `#2525258c` |
| `bling/ref/color/materials/basic/basic-18`       | `#7878801f`        | `#7878801f` |
| `bling/ref/color/materials/basic/basic-2`        | `#999999f7`        | `#999999f7` |
| `bling/ref/color/materials/basic/basic-20`       | `#60606799`        | `#60606799` |
| `bling/ref/color/materials/basic/basic-21`       | `#6a717d00`        | `#6a717d00` |
| `bling/ref/color/materials/basic/basic-22`       | `#ebebf599`        | `#ebebf599` |
| `bling/ref/color/materials/basic/basic-23`       | `#8e8e9300`        | `#8e8e9300` |
| `bling/ref/color/materials/basic/basic-24`       | `#f1f3f400`        | `#f1f3f400` |
| `bling/ref/color/materials/basic/basic-25`       | `#5f636800`        | `#5f636800` |
| `bling/ref/color/materials/basic/basic-26`       | `#ffffff00`        | `#ffffff00` |
| `bling/ref/color/materials/basic/basic-27`       | `#20212400`        | `#20212400` |
| `bling/ref/color/materials/basic/basic-28`       | `#e8eaed00`        | `#e8eaed00` |
| `bling/ref/color/materials/basic/basic-29`       | `#dadce000`        | `#dadce000` |
| `bling/ref/color/materials/basic/basic-3`        | `#5c5c5c`          | `#5c5c5c`   |
| `bling/ref/color/materials/basic/basic-30`       | `#464a4e00`        | `#464a4e00` |
| `bling/ref/color/materials/basic/basic-4`        | `#b3b3b3d1`        | `#b3b3b3d1` |
| `bling/ref/color/materials/basic/basic-5`        | `#383838`          | `#383838`   |
| `bling/ref/color/materials/basic/basic-6`        | `#a6a6a6b2`        | `#a6a6a6b2` |
| `bling/ref/color/materials/basic/basic-7`        | `#333333`          | `#333333`   |
| `bling/ref/color/materials/basic/basic-8`        | `#bfbfbf70`        | `#bfbfbf70` |
| `bling/ref/color/materials/basic/basic-9`        | `#0d0d0d`          | `#0d0d0d`   |
| `bling/ref/color/materials/basic/basic_19`       | `#7676803d`        | `#7676803d` |
| `bling/ref/color/materials/basic/overlay-dark`   | `#00000033`        | `#00000033` |
| `bling/ref/color/materials/basic/overlay-light`  | `#00000033`        | `#00000033` |
| `bling/ref/color/materials/blue/blue-1`          | `#15367929`        | `#15367929` |
| `bling/ref/color/materials/blue/blue-2`          | `#51679429`        | `#51679429` |
| `bling/ref/color/materials/chrome/dark-90%`      | `#1c1c1ce5`        | `#1c1c1ce5` |
| `bling/ref/color/materials/chrome/dark_70%`      | `#1c1c1cb2`        | `#1c1c1cb2` |
| `bling/ref/color/materials/chrome/light-0-75%`   | `#ffffffbf`        | `#ffffffbf` |
| `bling/ref/color/materials/chrome/light-1-34%`   | `#7c7c7c`          | `#7c7c7c`   |
| `bling/ref/color/materials/regular/dark-0-41%`   | `#00000069`        | `#00000069` |
| `bling/ref/color/materials/regular/light-0-25%`  | `#ffffff40`        | `#ffffff40` |
| `bling/ref/color/materials/regular/light-0-60%`  | `#ffffff99`        | `#ffffff99` |
| `bling/ref/color/materials/thick/dark-0-60%`     | `#00000099`        | `#00000099` |
| `bling/ref/color/materials/thick/light-0-34%`    | `#ffffff57`        | `#ffffff57` |
| `bling/ref/color/materials/thick/light-0-84%`    | `#ffffffd6`        | `#ffffffd6` |
| `bling/ref/color/materials/thin/dark-0-26%`      | `#00000042`        | `#00000042` |
| `bling/ref/color/materials/thin/light-0-40%`     | `#ffffff66`        | `#ffffff66` |
| `bling/ref/color/materials/thin/light-0-5%`      | `#ffffff0d`        | `#ffffff0d` |
| `bling/ref/color/materials/ultrathin/dark-0-3%`  | `#00000008`        | `#00000008` |
| `bling/ref/color/materials/ultrathin/light-0-3%` | `#ffffff08`        | `#ffffff08` |
| `bling/ref/color/materials/ultrathin/light-0-7%` | `#ffffff12`        | `#ffffff12` |

### bling/ref/color/miscellaneous

| Variable Name                          | Value / Definition | Preview   |
| :------------------------------------- | :----------------- | :-------- |
| `bling/ref/color/miscellaneous/green`  | `#27c840`          | `#27c840` |
| `bling/ref/color/miscellaneous/red`    | `#ff5f57`          | `#ff5f57` |
| `bling/ref/color/miscellaneous/yellow` | `#febc2f`          | `#febc2f` |

### bling/ref/color/static

| Variable Name                       | Value / Definition | Preview   |
| :---------------------------------- | :----------------- | :-------- |
| `bling/ref/color/static/blue/100`   | `#d2e3fc`          | `#d2e3fc` |
| `bling/ref/color/static/blue/200`   | `#aecbfa`          | `#aecbfa` |
| `bling/ref/color/static/blue/25`    | `#f2f6ff`          | `#f2f6ff` |
| `bling/ref/color/static/blue/300`   | `#8ab4f8`          | `#8ab4f8` |
| `bling/ref/color/static/blue/350`   | `#60abff`          | `#60abff` |
| `bling/ref/color/static/blue/400`   | `#669df6`          | `#669df6` |
| `bling/ref/color/static/blue/50`    | `#e8f0fe`          | `#e8f0fe` |
| `bling/ref/color/static/blue/500`   | `#4285f4`          | `#4285f4` |
| `bling/ref/color/static/blue/600`   | `#1a73e8`          | `#1a73e8` |
| `bling/ref/color/static/blue/700`   | `#1967d2`          | `#1967d2` |
| `bling/ref/color/static/blue/75`    | `#e9f4ff`          | `#e9f4ff` |
| `bling/ref/color/static/blue/750`   | `#0b57d0`          | `#0b57d0` |
| `bling/ref/color/static/blue/800`   | `#185abc`          | `#185abc` |
| `bling/ref/color/static/blue/900`   | `#174ea6`          | `#174ea6` |
| `bling/ref/color/static/cyan/100`   | `#cbf0f8`          | `#cbf0f8` |
| `bling/ref/color/static/cyan/200`   | `#a1e4f2`          | `#a1e4f2` |
| `bling/ref/color/static/cyan/300`   | `#78d9ec`          | `#78d9ec` |
| `bling/ref/color/static/cyan/400`   | `#4ecde6`          | `#4ecde6` |
| `bling/ref/color/static/cyan/50`    | `#e4f7fb`          | `#e4f7fb` |
| `bling/ref/color/static/cyan/500`   | `#24c1e0`          | `#24c1e0` |
| `bling/ref/color/static/cyan/600`   | `#12b5cb`          | `#12b5cb` |
| `bling/ref/color/static/cyan/700`   | `#129eaf`          | `#129eaf` |
| `bling/ref/color/static/cyan/800`   | `#098591`          | `#098591` |
| `bling/ref/color/static/cyan/900`   | `#007b83`          | `#007b83` |
| `bling/ref/color/static/green/100`  | `#ceead6`          | `#ceead6` |
| `bling/ref/color/static/green/200`  | `#a8dab5`          | `#a8dab5` |
| `bling/ref/color/static/green/300`  | `#81c995`          | `#81c995` |
| `bling/ref/color/static/green/400`  | `#5bb974`          | `#5bb974` |
| `bling/ref/color/static/green/50`   | `#e6f4ea`          | `#e6f4ea` |
| `bling/ref/color/static/green/500`  | `#34a853`          | `#34a853` |
| `bling/ref/color/static/green/600`  | `#1e8e3e`          | `#1e8e3e` |
| `bling/ref/color/static/green/700`  | `#188038`          | `#188038` |
| `bling/ref/color/static/green/800`  | `#137333`          | `#137333` |
| `bling/ref/color/static/green/900`  | `#0d652d`          | `#0d652d` |
| `bling/ref/color/static/grey/100`   | `#f1f3f4`          | `#f1f3f4` |
| `bling/ref/color/static/grey/150`   | `#f2f2f6`          | `#f2f2f6` |
| `bling/ref/color/static/grey/200`   | `#e8eaed`          | `#e8eaed` |
| `bling/ref/color/static/grey/300`   | `#d9dce1`          | `#d9dce1` |
| `bling/ref/color/static/grey/320`   | `#d1d5db`          | `#d1d5db` |
| `bling/ref/color/static/grey/325`   | `#d9e6f4`          | `#d9e6f4` |
| `bling/ref/color/static/grey/330`   | `#dde0e1`          | `#dde0e1` |
| `bling/ref/color/static/grey/350`   | `#c7c7c7`          | `#c7c7c7` |
| `bling/ref/color/static/grey/400`   | `#bdc1c6`          | `#bdc1c6` |
| `bling/ref/color/static/grey/50`    | `#f8f9fa`          | `#f8f9fa` |
| `bling/ref/color/static/grey/500`   | `#9aa0a6`          | `#9aa0a6` |
| `bling/ref/color/static/grey/550`   | `#a3a4ac`          | `#a3a4ac` |
| `bling/ref/color/static/grey/600`   | `#80868b`          | `#80868b` |
| `bling/ref/color/static/grey/700`   | `#5f6367`          | `#5f6367` |
| `bling/ref/color/static/grey/750`   | `#7c7e82`          | `#7c7e82` |
| `bling/ref/color/static/grey/770`   | `#464a4e`          | `#464a4e` |
| `bling/ref/color/static/grey/800`   | `#3c4043`          | `#3c4043` |
| `bling/ref/color/static/grey/810`   | `#3c444d`          | `#3c444d` |
| `bling/ref/color/static/grey/820`   | `#3a3b3d`          | `#3a3b3d` |
| `bling/ref/color/static/grey/830`   | `#363739`          | `#363739` |
| `bling/ref/color/static/grey/850`   | `#33373a`          | `#33373a` |
| `bling/ref/color/static/grey/870`   | `#38393c`          | `#38393c` |
| `bling/ref/color/static/grey/900`   | `#202124`          | `#202124` |
| `bling/ref/color/static/grey/950`   | `#1c1c1e`          | `#1c1c1e` |
| `bling/ref/color/static/grey/black` | `#000000`          | `#000000` |
| `bling/ref/color/static/grey/white` | `#ffffff`          | `#ffffff` |
| `bling/ref/color/static/orange/100` | `#fedfc8`          | `#fedfc8` |
| `bling/ref/color/static/orange/200` | `#fdc69c`          | `#fdc69c` |
| `bling/ref/color/static/orange/300` | `#fcad70`          | `#fcad70` |
| `bling/ref/color/static/orange/400` | `#fa903e`          | `#fa903e` |
| `bling/ref/color/static/orange/50`  | `#feefe3`          | `#feefe3` |
| `bling/ref/color/static/orange/500` | `#fa7b17`          | `#fa7b17` |
| `bling/ref/color/static/orange/600` | `#e8710a`          | `#e8710a` |
| `bling/ref/color/static/orange/700` | `#d56e0c`          | `#d56e0c` |
| `bling/ref/color/static/orange/800` | `#c26401`          | `#c26401` |
| `bling/ref/color/static/orange/900` | `#b06000`          | `#b06000` |
| `bling/ref/color/static/pink/100`   | `#fdcfe8`          | `#fdcfe8` |
| `bling/ref/color/static/pink/200`   | `#fba9d6`          | `#fba9d6` |
| `bling/ref/color/static/pink/300`   | `#ff8bcb`          | `#ff8bcb` |
| `bling/ref/color/static/pink/400`   | `#ff63b8`          | `#ff63b8` |
| `bling/ref/color/static/pink/50`    | `#fde7f3`          | `#fde7f3` |
| `bling/ref/color/static/pink/500`   | `#f439a0`          | `#f439a0` |
| `bling/ref/color/static/pink/600`   | `#e52592`          | `#e52592` |
| `bling/ref/color/static/pink/700`   | `#d01884`          | `#d01884` |
| `bling/ref/color/static/pink/800`   | `#b80672`          | `#b80672` |
| `bling/ref/color/static/pink/900`   | `#9c166b`          | `#9c166b` |
| `bling/ref/color/static/purple/100` | `#e9d2fd`          | `#e9d2fd` |
| `bling/ref/color/static/purple/200` | `#d7aefb`          | `#d7aefb` |
| `bling/ref/color/static/purple/300` | `#c58af9`          | `#c58af9` |
| `bling/ref/color/static/purple/400` | `#af5cf7`          | `#af5cf7` |
| `bling/ref/color/static/purple/50`  | `#f3e8fd`          | `#f3e8fd` |
| `bling/ref/color/static/purple/500` | `#a142f4`          | `#a142f4` |
| `bling/ref/color/static/purple/600` | `#9334e6`          | `#9334e6` |
| `bling/ref/color/static/purple/700` | `#8430ce`          | `#8430ce` |
| `bling/ref/color/static/purple/800` | `#7627bb`          | `#7627bb` |
| `bling/ref/color/static/purple/900` | `#681da8`          | `#681da8` |
| `bling/ref/color/static/red/100`    | `#fad2cf`          | `#fad2cf` |
| `bling/ref/color/static/red/200`    | `#f6aea9`          | `#f6aea9` |
| `bling/ref/color/static/red/300`    | `#f28b82`          | `#f28b82` |
| `bling/ref/color/static/red/400`    | `#ee675c`          | `#ee675c` |
| `bling/ref/color/static/red/50`     | `#fce8e6`          | `#fce8e6` |
| `bling/ref/color/static/red/500`    | `#ea4335`          | `#ea4335` |
| `bling/ref/color/static/red/600`    | `#d93025`          | `#d93025` |
| `bling/ref/color/static/red/700`    | `#c5221f`          | `#c5221f` |
| `bling/ref/color/static/red/800`    | `#b31412`          | `#b31412` |
| `bling/ref/color/static/red/900`    | `#a50e0e`          | `#a50e0e` |
| `bling/ref/color/static/yellow/100` | `#feefc3`          | `#feefc3` |
| `bling/ref/color/static/yellow/200` | `#fde293`          | `#fde293` |
| `bling/ref/color/static/yellow/300` | `#fdd663`          | `#fdd663` |
| `bling/ref/color/static/yellow/400` | `#fcc934`          | `#fcc934` |
| `bling/ref/color/static/yellow/50`  | `#fef7e0`          | `#fef7e0` |
| `bling/ref/color/static/yellow/500` | `#fbbc04`          | `#fbbc04` |
| `bling/ref/color/static/yellow/600` | `#f9ab00`          | `#f9ab00` |
| `bling/ref/color/static/yellow/700` | `#f29900`          | `#f29900` |
| `bling/ref/color/static/yellow/800` | `#ea8600`          | `#ea8600` |
| `bling/ref/color/static/yellow/900` | `#e37400`          | `#e37400` |

### bling/ref/elevation

| Variable Name             | Value / Definition | Preview |
| :------------------------ | :----------------- | :------ |
| `bling/ref/elevation/0`   | `0`                | —       |
| `bling/ref/elevation/0,5` | `0.5`              | —       |
| `bling/ref/elevation/1`   | `1`                | —       |
| `bling/ref/elevation/10`  | `10`               | —       |
| `bling/ref/elevation/100` | `100`              | —       |
| `bling/ref/elevation/12`  | `12`               | —       |
| `bling/ref/elevation/15`  | `15`               | —       |
| `bling/ref/elevation/16`  | `16`               | —       |
| `bling/ref/elevation/2`   | `2`                | —       |
| `bling/ref/elevation/20`  | `20`               | —       |
| `bling/ref/elevation/3`   | `3`                | —       |
| `bling/ref/elevation/31`  | `31`               | —       |
| `bling/ref/elevation/32`  | `32`               | —       |
| `bling/ref/elevation/4`   | `4`                | —       |
| `bling/ref/elevation/5`   | `5`                | —       |
| `bling/ref/elevation/6`   | `6`                | —       |
| `bling/ref/elevation/75`  | `75`               | —       |
| `bling/ref/elevation/8`   | `8`                | —       |

______________________________________________________________________

## 3. Bling Typography

Variables from the `System styles` collection (`bling/font/*`).

### bling/font/font-family

| Variable Name                    | Value / Definition | Preview |
| :------------------------------- | :----------------- | :------ |
| `bling/font/font-family/badge`   | `SF Pro Rounded`   | —       |
| `bling/font/font-family/default` | `SF Pro`           | —       |
| `bling/font/font-family/tab`     | `SF Pro Text`      | —       |

### bling/font/font-size

| Variable Name                                                    | Value / Definition | Preview |
| :--------------------------------------------------------------- | :----------------- | :------ |
| `bling/font/font-size/badge/badge-extra-small`                   | `8`                | —       |
| `bling/font/font-size/badge/badge-large`                         | `12`               | —       |
| `bling/font/font-size/badge/badge-medium`                        | `11`               | —       |
| `bling/font/font-size/badge/badge-small`                         | `9`                | —       |
| `bling/font/font-size/body/body-extra-large`                     | `19`               | —       |
| `bling/font/font-size/body/body-extra-small`                     | `9`                | —       |
| `bling/font/font-size/body/body-large`                           | `17`               | —       |
| `bling/font/font-size/body/body-medium`                          | `15`               | —       |
| `bling/font/font-size/body/body-small`                           | `14`               | —       |
| `bling/font/font-size/caption/caption-1`                         | `12`               | —       |
| `bling/font/font-size/caption/caption-2`                         | `11`               | —       |
| `bling/font/font-size/footnote/footnote`                         | `13`               | —       |
| `bling/font/font-size/headline/headline`                         | `17`               | —       |
| `bling/font/font-size/subhead/subhead`                           | `15`               | —       |
| `bling/font/font-size/subhead/subhead-2`                         | `15`               | —       |
| `bling/font/font-size/symbols/symbols-extra-extra-large-regular` | `11`               | —       |
| `bling/font/font-size/symbols/symbols-extra-large`               | `40`               | —       |
| `bling/font/font-size/symbols/symbols-extra-small`               | `14`               | —       |
| `bling/font/font-size/symbols/symbols-large`                     | `26`               | —       |
| `bling/font/font-size/symbols/symbols-medium`                    | `22`               | —       |
| `bling/font/font-size/symbols/symbols-small`                     | `19`               | —       |
| `bling/font/font-size/title/title-1`                             | `28`               | —       |
| `bling/font/font-size/title/title-2`                             | `22`               | —       |
| `bling/font/font-size/title/title-3`                             | `20`               | —       |
| `bling/font/font-size/title/title-large`                         | `34`               | —       |

### bling/font/font-weight

| Variable Name                     | Value / Definition | Preview |
| :-------------------------------- | :----------------- | :------ |
| `bling/font/font-weight/black`    | `Black`            | —       |
| `bling/font/font-weight/bold`     | `Bold`             | —       |
| `bling/font/font-weight/light`    | `Light`            | —       |
| `bling/font/font-weight/medium`   | `Medium`           | —       |
| `bling/font/font-weight/regular`  | `Regular`          | —       |
| `bling/font/font-weight/semibold` | `Semibold`         | —       |

### bling/font/letter-spacing

| Variable Name                                                         | Value / Definition | Preview |
| :-------------------------------------------------------------------- | :----------------- | :------ |
| `bling/font/letter-spacing/badge/badge-extra-small`                   | `0.05`             | —       |
| `bling/font/letter-spacing/badge/badge-large`                         | `0`                | —       |
| `bling/font/letter-spacing/badge/badge-medium`                        | `0.07`             | —       |
| `bling/font/letter-spacing/badge/badge-small`                         | `0`                | —       |
| `bling/font/letter-spacing/body/body-extra-large`                     | `-0.74`            | —       |
| `bling/font/letter-spacing/body/body-extra-small`                     | `0`                | —       |
| `bling/font/letter-spacing/body/body-large-tight`                     | `-0.41`            | —       |
| `bling/font/letter-spacing/body/body-large-wide`                      | `-0.43`            | —       |
| `bling/font/letter-spacing/body/body-medium-tight`                    | `-0.25`            | —       |
| `bling/font/letter-spacing/body/body-medium-wide`                     | `-0.31`            | —       |
| `bling/font/letter-spacing/body/body-small`                           | `-0.17`            | —       |
| `bling/font/letter-spacing/caption/caption-1`                         | `0.07`             | —       |
| `bling/font/letter-spacing/caption/caption-2`                         | `0.07`             | —       |
| `bling/font/letter-spacing/footnote/footnote`                         | `-0.08`            | —       |
| `bling/font/letter-spacing/headline/headline`                         | `-0.4`             | —       |
| `bling/font/letter-spacing/subhead/subhead`                           | `-0.33`            | —       |
| `bling/font/letter-spacing/subhead/subhead-2`                         | `-0.33`            | —       |
| `bling/font/letter-spacing/symbols/symbols-extra-extra-large-regular` | `0`                | —       |
| `bling/font/letter-spacing/symbols/symbols-extra-large`               | `0`                | —       |
| `bling/font/letter-spacing/symbols/symbols-extra-small`               | `0`                | —       |
| `bling/font/letter-spacing/symbols/symbols-large`                     | `0`                | —       |
| `bling/font/letter-spacing/symbols/symbols-medium`                    | `0`                | —       |
| `bling/font/letter-spacing/symbols/symbols-small`                     | `0`                | —       |
| `bling/font/letter-spacing/title/title-1`                             | `0.4`              | —       |
| `bling/font/letter-spacing/title/title-2`                             | `0.4`              | —       |
| `bling/font/letter-spacing/title/title-3`                             | `-0.4`             | —       |
| `bling/font/letter-spacing/title/title-large`                         | `0.4`              | —       |

### bling/font/line-height

| Variable Name                                                      | Value / Definition | Preview |
| :----------------------------------------------------------------- | :----------------- | :------ |
| `bling/font/line-height/badge/badge-extra-small`                   | `13`               | —       |
| `bling/font/line-height/badge/badge-large`                         | `8`                | —       |
| `bling/font/line-height/badge/badge-medium`                        | `13`               | —       |
| `bling/font/line-height/badge/badge-small`                         | `10`               | —       |
| `bling/font/line-height/body/body-extra-large`                     | `22`               | —       |
| `bling/font/line-height/body/body-extra-small`                     | `13`               | —       |
| `bling/font/line-height/body/body-large`                           | `22`               | —       |
| `bling/font/line-height/body/body-medium`                          | `20`               | —       |
| `bling/font/line-height/body/body-small`                           | `20`               | —       |
| `bling/font/line-height/caption/caption-1`                         | `16`               | —       |
| `bling/font/line-height/caption/caption-2`                         | `13`               | —       |
| `bling/font/line-height/footnote/footnote`                         | `18`               | —       |
| `bling/font/line-height/headline/headline`                         | `22`               | —       |
| `bling/font/line-height/subhead/subhead`                           | `20`               | —       |
| `bling/font/line-height/subhead/subhead-2`                         | `18`               | —       |
| `bling/font/line-height/symbols/symbols-extra-extra-large-regular` | `16`               | —       |
| `bling/font/line-height/symbols/symbols-extra-large`               | `22`               | —       |
| `bling/font/line-height/symbols/symbols-extra-small`               | `22`               | —       |
| `bling/font/line-height/symbols/symbols-large`                     | `22`               | —       |
| `bling/font/line-height/symbols/symbols-medium`                    | `20`               | —       |
| `bling/font/line-height/symbols/symbols-small`                     | `22`               | —       |
| `bling/font/line-height/title/title-1`                             | `34`               | —       |
| `bling/font/line-height/title/title-2`                             | `28`               | —       |
| `bling/font/line-height/title/title-3`                             | `25`               | —       |
| `bling/font/line-height/title/title-large`                         | `41`               | —       |

______________________________________________________________________

## 4. Shape

Variables from the `System styles` collection (`bling/shape/*`).

### bling/shape/corner-radius

| Variable Name                             | Value / Definition | Preview |
| :---------------------------------------- | :----------------- | :------ |
| `bling/shape/corner-radius/2`             | `2`                | —       |
| `bling/shape/corner-radius/3`             | `3`                | —       |
| `bling/shape/corner-radius/4`             | `4`                | —       |
| `bling/shape/corner-radius/5`             | `5`                | —       |
| `bling/shape/corner-radius/6`             | `6`                | —       |
| `bling/shape/corner-radius/7`             | `7`                | —       |
| `bling/shape/corner-radius/8`             | `8`                | —       |
| `bling/shape/corner-radius/10`            | `10`               | —       |
| `bling/shape/corner-radius/11`            | `11`               | —       |
| `bling/shape/corner-radius/12`            | `12`               | —       |
| `bling/shape/corner-radius/13`            | `13`               | —       |
| `bling/shape/corner-radius/14`            | `14`               | —       |
| `bling/shape/corner-radius/15`            | `15`               | —       |
| `bling/shape/corner-radius/16`            | `16`               | —       |
| `bling/shape/corner-radius/18`            | `18`               | —       |
| `bling/shape/corner-radius/20`            | `20`               | —       |
| `bling/shape/corner-radius/22`            | `22`               | —       |
| `bling/shape/corner-radius/24`            | `24`               | —       |
| `bling/shape/corner-radius/26`            | `26`               | —       |
| `bling/shape/corner-radius/28`            | `28`               | —       |
| `bling/shape/corner-radius/32`            | `32`               | —       |
| `bling/shape/corner-radius/34`            | `34`               | —       |
| `bling/shape/corner-radius/36`            | `36`               | —       |
| `bling/shape/corner-radius/38`            | `38`               | —       |
| `bling/shape/corner-radius/fully-rounded` | `999`              | —       |

### bling/shape/spacing

| Variable Name             | Value / Definition | Preview |
| :------------------------ | :----------------- | :------ |
| `bling/shape/spacing/1`   | `1`                | —       |
| `bling/shape/spacing/2`   | `2`                | —       |
| `bling/shape/spacing/3`   | `3`                | —       |
| `bling/shape/spacing/4`   | `4`                | —       |
| `bling/shape/spacing/5`   | `5`                | —       |
| `bling/shape/spacing/6`   | `6`                | —       |
| `bling/shape/spacing/7`   | `7`                | —       |
| `bling/shape/spacing/8`   | `8`                | —       |
| `bling/shape/spacing/9`   | `9`                | —       |
| `bling/shape/spacing/10`  | `10`               | —       |
| `bling/shape/spacing/11`  | `11`               | —       |
| `bling/shape/spacing/12`  | `12`               | —       |
| `bling/shape/spacing/13`  | `13`               | —       |
| `bling/shape/spacing/14`  | `14`               | —       |
| `bling/shape/spacing/15`  | `15`               | —       |
| `bling/shape/spacing/16`  | `16`               | —       |
| `bling/shape/spacing/17`  | `17`               | —       |
| `bling/shape/spacing/18`  | `18`               | —       |
| `bling/shape/spacing/19`  | `19`               | —       |
| `bling/shape/spacing/20`  | `20`               | —       |
| `bling/shape/spacing/21`  | `21`               | —       |
| `bling/shape/spacing/24`  | `24`               | —       |
| `bling/shape/spacing/25`  | `25`               | —       |
| `bling/shape/spacing/26`  | `26`               | —       |
| `bling/shape/spacing/28`  | `28`               | —       |
| `bling/shape/spacing/29`  | `29`               | —       |
| `bling/shape/spacing/30`  | `30`               | —       |
| `bling/shape/spacing/32`  | `32`               | —       |
| `bling/shape/spacing/34`  | `34`               | —       |
| `bling/shape/spacing/36`  | `36`               | —       |
| `bling/shape/spacing/37`  | `37`               | —       |
| `bling/shape/spacing/39`  | `39`               | —       |
| `bling/shape/spacing/40`  | `40`               | —       |
| `bling/shape/spacing/44`  | `44`               | —       |
| `bling/shape/spacing/48`  | `48`               | —       |
| `bling/shape/spacing/54`  | `54`               | —       |
| `bling/shape/spacing/59`  | `59`               | —       |
| `bling/shape/spacing/60`  | `60`               | —       |
| `bling/shape/spacing/68`  | `68`               | —       |
| `bling/shape/spacing/85`  | `85`               | —       |
| `bling/shape/spacing/106` | `106`              | —       |

______________________________________________________________________

## 5. Elevation

Variables from the `System styles` collection (`bling/elevation/*`), grouped by
elevation level.

### bling/elevation/+1

| Variable Name                       | Value / Definition | Preview     |
| :---------------------------------- | :----------------- | :---------- |
| `bling/elevation/+1/Ambient/Blur`   | `2`                | —           |
| `bling/elevation/+1/Ambient/Color`  | `#3c3c433d`        | `#3c3c433d` |
| `bling/elevation/+1/Ambient/Spread` | `0`                | —           |
| `bling/elevation/+1/Ambient/X`      | `0`                | —           |
| `bling/elevation/+1/Ambient/Y`      | `1`                | —           |
| `bling/elevation/+1/Key/Blur`       | `3`                | —           |
| `bling/elevation/+1/Key/Color`      | `#3c3c4326`        | `#3c3c4326` |
| `bling/elevation/+1/Key/Spread`     | `1`                | —           |
| `bling/elevation/+1/Key/X`          | `0`                | —           |
| `bling/elevation/+1/Key/Y`          | `1`                | —           |

### bling/elevation/+2

| Variable Name                       | Value / Definition | Preview     |
| :---------------------------------- | :----------------- | :---------- |
| `bling/elevation/+2/Ambient/Blur`   | `2`                | —           |
| `bling/elevation/+2/Ambient/Color`  | `#3c3c433d`        | `#3c3c433d` |
| `bling/elevation/+2/Ambient/Spread` | `0`                | —           |
| `bling/elevation/+2/Ambient/X`      | `0`                | —           |
| `bling/elevation/+2/Ambient/Y`      | `1`                | —           |
| `bling/elevation/+2/Key/Blur`       | `6`                | —           |
| `bling/elevation/+2/Key/Color`      | `#3c3c4326`        | `#3c3c4326` |
| `bling/elevation/+2/Key/Spread`     | `2`                | —           |
| `bling/elevation/+2/Key/X`          | `0`                | —           |
| `bling/elevation/+2/Key/Y`          | `2`                | —           |

### bling/elevation/+3

| Variable Name                       | Value / Definition | Preview     |
| :---------------------------------- | :----------------- | :---------- |
| `bling/elevation/+3/Ambient/Blur`   | `8`                | —           |
| `bling/elevation/+3/Ambient/Color`  | `#3c3c4326`        | `#3c3c4326` |
| `bling/elevation/+3/Ambient/Spread` | `3`                | —           |
| `bling/elevation/+3/Ambient/X`      | `0`                | —           |
| `bling/elevation/+3/Ambient/Y`      | `4`                | —           |
| `bling/elevation/+3/Key/Blur`       | `3`                | —           |
| `bling/elevation/+3/Key/Color`      | `#3c3c433d`        | `#3c3c433d` |
| `bling/elevation/+3/Key/Spread`     | `0`                | —           |
| `bling/elevation/+3/Key/X`          | `0`                | —           |
| `bling/elevation/+3/Key/Y`          | `1`                | —           |

### bling/elevation/+4

| Variable Name                       | Value / Definition | Preview     |
| :---------------------------------- | :----------------- | :---------- |
| `bling/elevation/+4/Ambient/Blur`   | `10`               | —           |
| `bling/elevation/+4/Ambient/Color`  | `#3c3c4326`        | `#3c3c4326` |
| `bling/elevation/+4/Ambient/Spread` | `4`                | —           |
| `bling/elevation/+4/Ambient/X`      | `0`                | —           |
| `bling/elevation/+4/Ambient/Y`      | `6`                | —           |
| `bling/elevation/+4/Key/Blur`       | `3`                | —           |
| `bling/elevation/+4/Key/Color`      | `#3c3c433d`        | `#3c3c433d` |
| `bling/elevation/+4/Key/Spread`     | `0`                | —           |
| `bling/elevation/+4/Key/X`          | `0`                | —           |
| `bling/elevation/+4/Key/Y`          | `2`                | —           |

### bling/elevation/+5

| Variable Name                       | Value / Definition | Preview     |
| :---------------------------------- | :----------------- | :---------- |
| `bling/elevation/+5/Ambient/Blur`   | `12`               | —           |
| `bling/elevation/+5/Ambient/Color`  | `#3c3c433d`        | `#3c3c433d` |
| `bling/elevation/+5/Ambient/Spread` | `6`                | —           |
| `bling/elevation/+5/Ambient/X`      | `0`                | —           |
| `bling/elevation/+5/Ambient/Y`      | `8`                | —           |
| `bling/elevation/+5/Key/Blur`       | `4`                | —           |
| `bling/elevation/+5/Key/Color`      | `#3c3c433d`        | `#3c3c433d` |
| `bling/elevation/+5/Key/Spread`     | `0`                | —           |
| `bling/elevation/+5/Key/X`          | `0`                | —           |
| `bling/elevation/+5/Key/Y`          | `4`                | —           |

### bling/elevation/+6

| Variable Name                       | Value / Definition | Preview     |
| :---------------------------------- | :----------------- | :---------- |
| `bling/elevation/+6/Ambient/Blur`   | `1`                | —           |
| `bling/elevation/+6/Ambient/Color`  | `#00000014`        | `#00000014` |
| `bling/elevation/+6/Ambient/Spread` | `0`                | —           |
| `bling/elevation/+6/Ambient/X`      | `0`                | —           |
| `bling/elevation/+6/Ambient/Y`      | `3`                | —           |
| `bling/elevation/+6/Key/Blur`       | `8`                | —           |
| `bling/elevation/+6/Key/Color`      | `#3c3c4326`        | `#3c3c4326` |
| `bling/elevation/+6/Key/Spread`     | `0`                | —           |
| `bling/elevation/+6/Key/X`          | `0`                | —           |
| `bling/elevation/+6/Key/Y`          | `3`                | —           |

### bling/elevation/+7

| Variable Name                   | Value / Definition | Preview     |
| :------------------------------ | :----------------- | :---------- |
| `bling/elevation/+7/Key/Blur`   | `100`              | —           |
| `bling/elevation/+7/Key/Color`  | `#0000004d`        | `#0000004d` |
| `bling/elevation/+7/Key/Spread` | `0`                | —           |
| `bling/elevation/+7/Key/X`      | `0`                | —           |
| `bling/elevation/+7/Key/Y`      | `10`               | —           |

### bling/elevation/+8

| Variable Name                   | Value / Definition | Preview     |
| :------------------------------ | :----------------- | :---------- |
| `bling/elevation/+8/Key/Blur`   | `32`               | —           |
| `bling/elevation/+8/Key/Color`  | `#00000033`        | `#00000033` |
| `bling/elevation/+8/Key/Spread` | `0`                | —           |
| `bling/elevation/+8/Key/X`      | `0`                | —           |
| `bling/elevation/+8/Key/Y`      | `0`                | —           |

### bling/elevation/+9

| Variable Name                   | Value / Definition | Preview     |
| :------------------------------ | :----------------- | :---------- |
| `bling/elevation/+9/Key/Blur`   | `4`                | —           |
| `bling/elevation/+9/Key/Color`  | `#00000026`        | `#00000026` |
| `bling/elevation/+9/Key/Spread` | `0`                | —           |
| `bling/elevation/+9/Key/X`      | `0`                | —           |
| `bling/elevation/+9/Key/Y`      | `1`                | —           |

### bling/elevation/+10

| Variable Name                    | Value / Definition | Preview     |
| :------------------------------- | :----------------- | :---------- |
| `bling/elevation/+10/Key/Blur`   | `31`               | —           |
| `bling/elevation/+10/Key/Color`  | `#00000040`        | `#00000040` |
| `bling/elevation/+10/Key/Spread` | `0`                | —           |
| `bling/elevation/+10/Key/X`      | `0`                | —           |
| `bling/elevation/+10/Key/Y`      | `3`                | —           |

### bling/elevation/+11

| Variable Name                    | Value / Definition | Preview     |
| :------------------------------- | :----------------- | :---------- |
| `bling/elevation/+11/Key/Blur`   | `5`                | —           |
| `bling/elevation/+11/Key/Color`  | `#00000040`        | `#00000040` |
| `bling/elevation/+11/Key/Spread` | `0`                | —           |
| `bling/elevation/+11/Key/X`      | `0`                | —           |
| `bling/elevation/+11/Key/Y`      | `5`                | —           |

### bling/elevation/+13

| Variable Name                    | Value / Definition | Preview     |
| :------------------------------- | :----------------- | :---------- |
| `bling/elevation/+13/Key/Blur`   | `12`               | —           |
| `bling/elevation/+13/Key/Color`  | `#1f1f1f1f`        | `#1f1f1f1f` |
| `bling/elevation/+13/Key/Spread` | `0`                | —           |
| `bling/elevation/+13/Key/X`      | `0`                | —           |
| `bling/elevation/+13/Key/Y`      | `4`                | —           |

### bling/elevation/+14

| Variable Name                    | Value / Definition | Preview     |
| :------------------------------- | :----------------- | :---------- |
| `bling/elevation/+14/Key/Blur`   | `6`                | —           |
| `bling/elevation/+14/Key/Color`  | `#00000012`        | `#00000012` |
| `bling/elevation/+14/Key/Spread` | `0`                | —           |
| `bling/elevation/+14/Key/X`      | `0`                | —           |
| `bling/elevation/+14/Key/Y`      | `6`                | —           |

### bling/elevation/+ 15

| Variable Name                     | Value / Definition | Preview   |
| :-------------------------------- | :----------------- | :-------- |
| `bling/elevation/+ 15/Key/Blur`   | `0`                | —         |
| `bling/elevation/+ 15/Key/Color`  | `#f9f9f9`          | `#f9f9f9` |
| `bling/elevation/+ 15/Key/Spread` | `0`                | —         |
| `bling/elevation/+ 15/Key/X`      | `0`                | —         |
| `bling/elevation/+ 15/Key/Y`      | `0.5`              | —         |

### bling/elevation/+ 16

| Variable Name                     | Value / Definition | Preview     |
| :-------------------------------- | :----------------- | :---------- |
| `bling/elevation/+ 16/Key/Blur`   | `3`                | —           |
| `bling/elevation/+ 16/Key/Color`  | `#00000040`        | `#00000040` |
| `bling/elevation/+ 16/Key/Spread` | `0`                | —           |
| `bling/elevation/+ 16/Key/X`      | `0`                | —           |
| `bling/elevation/+ 16/Key/Y`      | `1`                | —           |

### bling/elevation/+ 17

| Variable Name                     | Value / Definition | Preview     |
| :-------------------------------- | :----------------- | :---------- |
| `bling/elevation/+ 17/Key/Blur`   | `16`               | —           |
| `bling/elevation/+ 17/Key/Color`  | `#00000014`        | `#00000014` |
| `bling/elevation/+ 17/Key/Spread` | `0`                | —           |
| `bling/elevation/+ 17/Key/X`      | `0`                | —           |
| `bling/elevation/+ 17/Key/Y`      | `2`                | —           |

### bling/elevation/+ 18

| Variable Name                     | Value / Definition | Preview     |
| :-------------------------------- | :----------------- | :---------- |
| `bling/elevation/+ 18/Key/Blur`   | `20`               | —           |
| `bling/elevation/+ 18/Key/Color`  | `#0000000f`        | `#0000000f` |
| `bling/elevation/+ 18/Key/Spread` | `0`                | —           |
| `bling/elevation/+ 18/Key/X`      | `0`                | —           |
| `bling/elevation/+ 18/Key/Y`      | `2`                | —           |

### bling/elevation/+ 19

| Variable Name                     | Value / Definition | Preview     |
| :-------------------------------- | :----------------- | :---------- |
| `bling/elevation/+ 19/Key/Blur`   | `75`               | —           |
| `bling/elevation/+ 19/Key/Color`  | `#0000002e`        | `#0000002e` |
| `bling/elevation/+ 19/Key/Spread` | `0`                | —           |
| `bling/elevation/+ 19/Key/X`      | `0`                | —           |
| `bling/elevation/+ 19/Key/Y`      | `15`               | —           |

### bling/elevation/+ 20

| Variable Name                     | Value / Definition | Preview     |
| :-------------------------------- | :----------------- | :---------- |
| `bling/elevation/+ 20/Key/Blur`   | `31`               | —           |
| `bling/elevation/+ 20/Key/Color`  | `#0000001f`        | `#0000001f` |
| `bling/elevation/+ 20/Key/Spread` | `0`                | —           |
| `bling/elevation/+ 20/Key/X`      | `0`                | —           |
| `bling/elevation/+ 20/Key/Y`      | `0`                | —           |

### bling/elevation/Icon shadow

| Variable Name                            | Value / Definition | Preview     |
| :--------------------------------------- | :----------------- | :---------- |
| `bling/elevation/Icon shadow/Key/Blur`   | `3`                | —           |
| `bling/elevation/Icon shadow/Key/Color`  | `#0000001a`        | `#0000001a` |
| `bling/elevation/Icon shadow/Key/Spread` | `0`                | —           |
| `bling/elevation/Icon shadow/Key/X`      | `0`                | —           |
| `bling/elevation/Icon shadow/Key/Y`      | `1`                | —           |

### bling/elevation/Keyboard bar

| Variable Name                             | Value / Definition | Preview     |
| :---------------------------------------- | :----------------- | :---------- |
| `bling/elevation/Keyboard bar/Key/Blur`   | `32`               | —           |
| `bling/elevation/Keyboard bar/Key/Color`  | `#00000012`        | `#00000012` |
| `bling/elevation/Keyboard bar/Key/Spread` | `0`                | —           |
| `bling/elevation/Keyboard bar/Key/X`      | `0`                | —           |
| `bling/elevation/Keyboard bar/Key/Y`      | `0`                | —           |

______________________________________________________________________

## 6. Styles

Composite Figma styles (`47` text styles, `31` effect styles, and `45` paint
styles) that build on the variables above.

### Text Styles

| Variable Name                          | Value / Definition            | Preview |
| :------------------------------------- | :---------------------------- | :------ |
| `Badge/Badge Extra Small (Medium)`     | `SF Pro Rounded Medium 8/13`  | —       |
| `Badge/Badge Large (Black)`            | `SF Pro Rounded Black 12/8`   | —       |
| `Badge/Badge Medium (Medium)`          | `SF Pro Rounded Medium 11/13` | —       |
| `Badge/Badge Small (Medium)`           | `SF Pro Rounded Medium 9/10`  | —       |
| `Body/Extra Large (Regular)`           | `SF Pro Regular 19/22`        | —       |
| `Body/Extra Small (Medium)`            | `SF Pro Medium 9/13`          | —       |
| `Body/Large (Medium)`                  | `SF Pro Medium 17/22`         | —       |
| `Body/Large (Regular)`                 | `SF Pro Regular 17/22`        | —       |
| `Body/Large (Semibold)`                | `SF Pro Semibold 17/22`       | —       |
| `Body/Medium (Medium)`                 | `SF Pro Medium 15/20`         | —       |
| `Body/Medium (Regular)`                | `SF Pro Regular 15/20`        | —       |
| `Body/Medium (Semibold)`               | `SF Pro Semibold 15/20`       | —       |
| `Body/Small (Medium)`                  | `SF Pro Text Medium 14/20`    | —       |
| `Body/Small (Regular)`                 | `SF Pro Text Regular 14/20`   | —       |
| `Body/Small (Rounded)`                 | `SF Pro Rounded Medium 14/20` | —       |
| `Body/Small (Semibold)`                | `SF Pro Text Semibold 14/20`  | —       |
| `Caption/Caption 1 (Regular)`          | `SF Pro Regular 12/16`        | —       |
| `Caption/Caption 1 (Semibold)`         | `SF Pro Semibold 12/16`       | —       |
| `Caption/Caption 2 (Regular)`          | `SF Pro Regular 11/13`        | —       |
| `Caption/Caption 2 (Semibold)`         | `SF Pro Semibold 11/13`       | —       |
| `Footnote/Footnote (Medium)`           | `SF Pro Medium 13/18`         | —       |
| `Footnote/Footnote (Regular)`          | `SF Pro Regular 13/18`        | —       |
| `Footnote/Footnote (Semibold)`         | `SF Pro Semibold 13/18`       | —       |
| `Headline/Headline (Medium)`           | `SF Pro Medium 17/22`         | —       |
| `Headline/Headline (Semibold)`         | `SF Pro Semibold 17/22`       | —       |
| `Subhead/Subhead (Regular)`            | `SF Pro Regular 15/20`        | —       |
| `Subhead/Subhead (Semibold)`           | `SF Pro Semibold 15/20`       | —       |
| `Subhead/Subhead 2 (Regular)`          | `SF Pro Regular 15/18`        | —       |
| `Subhead/Subhead 2 (Semibold)`         | `SF Pro Semibold 15/18`       | —       |
| `Symbols/Extra Extra Small (Semibold)` | `SF Pro Semibold 11/16`       | —       |
| `Symbols/Extra Large (Regular)`        | `SF Pro Regular 40/22`        | —       |
| `Symbols/Extra Small (Medium)`         | `SF Pro Medium 14/22`         | —       |
| `Symbols/Extra Small (Semibold)`       | `SF Pro Semibold 14/22`       | —       |
| `Symbols/Large (Medium)`               | `SF Pro Medium 26/22`         | —       |
| `Symbols/Large (Regular)`              | `SF Pro Regular 26/22`        | —       |
| `Symbols/Medium (Medium)`              | `SF Pro Medium 22/20`         | —       |
| `Symbols/Small (Medium)`               | `SF Pro Medium 19/22`         | —       |
| `Symbols/Small (Regular)`              | `SF Pro Regular 19/22`        | —       |
| `Title/Titile Large (Regular)`         | `SF Pro Regular 34/41`        | —       |
| `Title/Title 1 (Bold)`                 | `SF Pro Bold 28/34`           | —       |
| `Title/Title 1 (Regular)`              | `SF Pro Regular 28/34`        | —       |
| `Title/Title 2 (Bold)`                 | `SF Pro Bold 22/28`           | —       |
| `Title/Title 2 (Medium)`               | `SF Pro Medium 22/28`         | —       |
| `Title/Title 2 (Regular)`              | `SF Pro Regular 22/28`        | —       |
| `Title/Title 3 (Bold)`                 | `SF Pro Bold 20/25`           | —       |
| `Title/Title 3 (Regular)`              | `SF Pro Regular 20/25`        | —       |
| `Title/Title Large (Bold)`             | `SF Pro Bold 34/41`           | —       |

### Effect Styles

| Variable Name                       | Value / Definition                                      | Preview                                                 |
| :---------------------------------- | :------------------------------------------------------ | :------------------------------------------------------ |
| `Elevation/Elevation +1`            | `#3c3c433d 0px 1px 2px 0px; #3c3c4326 0px 1px 3px 1px`  | `#3c3c433d 0px 1px 2px 0px; #3c3c4326 0px 1px 3px 1px`  |
| `Elevation/Elevation +10`           | `#00000040 0px 3px 31px 0px`                            | `#00000040 0px 3px 31px 0px`                            |
| `Elevation/Elevation +11`           | `#00000040 0px 5px 5px 0px`                             | `#00000040 0px 5px 5px 0px`                             |
| `Elevation/Elevation +12`           | `#00000014 0px 4px 8px 3px`                             | `#00000014 0px 4px 8px 3px`                             |
| `Elevation/Elevation +13`           | `#1f1f1f1f 0px 4px 12px 0px`                            | `#1f1f1f1f 0px 4px 12px 0px`                            |
| `Elevation/Elevation +14`           | `#00000012 0px 6px 6px 0px`                             | `#00000012 0px 6px 6px 0px`                             |
| `Elevation/Elevation +15`           | `#f9f9f9 0px 0.5px 0px 0px`                             | `#f9f9f9 0px 0.5px 0px 0px`                             |
| `Elevation/Elevation +16`           | `#00000040 0px 1px 3px 0px`                             | `#00000040 0px 1px 3px 0px`                             |
| `Elevation/Elevation +17`           | `#00000014 0px 2px 16px 0px`                            | `#00000014 0px 2px 16px 0px`                            |
| `Elevation/Elevation +18`           | `#0000000f 0px 2px 20px 0px`                            | `#0000000f 0px 2px 20px 0px`                            |
| `Elevation/Elevation +19`           | `#0000002e 0px 15px 75px 0px`                           | `#0000002e 0px 15px 75px 0px`                           |
| `Elevation/Elevation +2`            | `#3c3c433d 0px 1px 2px 0px; #3c3c4326 0px 2px 6px 2px`  | `#3c3c433d 0px 1px 2px 0px; #3c3c4326 0px 2px 6px 2px`  |
| `Elevation/Elevation +20`           | `#0000001f 0px 0px 31px 0px`                            | `#0000001f 0px 0px 31px 0px`                            |
| `Elevation/Elevation +3`            | `#3c3c4326 0px 4px 8px 3px; #3c3c433d 0px 1px 3px 0px`  | `#3c3c4326 0px 4px 8px 3px; #3c3c433d 0px 1px 3px 0px`  |
| `Elevation/Elevation +4`            | `#3c3c4326 0px 6px 10px 4px; #3c3c433d 0px 2px 3px 0px` | `#3c3c4326 0px 6px 10px 4px; #3c3c433d 0px 2px 3px 0px` |
| `Elevation/Elevation +5`            | `#3c3c433d 0px 8px 12px 6px; #3c3c433d 0px 4px 4px 0px` | `#3c3c433d 0px 8px 12px 6px; #3c3c433d 0px 4px 4px 0px` |
| `Elevation/Elevation +6`            | `#00000014 0px 3px 1px 0px; #3c3c4326 0px 3px 8px 0px`  | `#00000014 0px 3px 1px 0px; #3c3c4326 0px 3px 8px 0px`  |
| `Elevation/Elevation +7`            | `#0000004d 0px 10px 100px 0px; BACKGROUND_BLUR 130px`   | `#0000004d 0px 10px 100px 0px; BACKGROUND_BLUR 130px`   |
| `Elevation/Elevation +8`            | `#00000033 0px 0px 32px 0px`                            | `#00000033 0px 0px 32px 0px`                            |
| `Elevation/Elevation +9`            | `#00000026 0px 1px 4px 0px`                             | `#00000026 0px 1px 4px 0px`                             |
| `Elevation/Elevation Icon shadow`   | `#0000001a 0px 1px 3px 0px`                             | `#0000001a 0px 1px 3px 0px`                             |
| `Elevation/Elevation keyboard bar`  | `#00000012 0px 0px 32px 0px`                            | `#00000012 0px 0px 32px 0px`                            |
| `Glass/Clear/Dark`                  | `GLASS 5px`                                             | —                                                       |
| `Glass/Clear/Light`                 | `GLASS 5px`                                             | —                                                       |
| `Glass/Regular/Dark`                | `GLASS 20px`                                            | —                                                       |
| `Glass/Regular/Light`               | `GLASS 20px`                                            | —                                                       |
| `Material Blurs/Chrome Material`    | `BACKGROUND_BLUR 56px`                                  | —                                                       |
| `Material Blurs/Regular Material`   | `BACKGROUND_BLUR 104px`                                 | —                                                       |
| `Material Blurs/Thick Material`     | `BACKGROUND_BLUR 104px`                                 | —                                                       |
| `Material Blurs/Thin Material`      | `BACKGROUND_BLUR 104px`                                 | —                                                       |
| `Material Blurs/Ultrathin Material` | `BACKGROUND_BLUR 104px`                                 | —                                                       |

### Paint Styles

| Variable Name                                                       | Value / Definition                                                          | Preview                                                                     |
| :------------------------------------------------------------------ | :-------------------------------------------------------------------------- | :-------------------------------------------------------------------------- |
| `bling/sys/materials/components/keyboards/dark/accent-blue`         | `#0091ff`                                                                   | `#0091ff`                                                                   |
| `bling/sys/materials/components/keyboards/dark/accent-white`        | `#ffffff`                                                                   | `#ffffff`                                                                   |
| `bling/sys/materials/components/keyboards/dark/fill`                | `#2c2c2e (LINEAR_DODGE)`                                                    | `#2c2c2e (LINEAR_DODGE)`                                                    |
| `bling/sys/materials/components/keyboards/dark/primary`             | `#a6a6a6 (LINEAR_DODGE)`                                                    | `#a6a6a6 (LINEAR_DODGE)`                                                    |
| `bling/sys/materials/components/keyboards/dark/secondary`           | `#4d4d4d (LINEAR_DODGE)`                                                    | `#4d4d4d (LINEAR_DODGE)`                                                    |
| `bling/sys/materials/components/keyboards/dark/vibrant-primary`     | `#ffffff`                                                                   | `#ffffff`                                                                   |
| `bling/sys/materials/components/keyboards/dark/vibrant-quaternary`  | `#ffffffab`                                                                 | `#ffffffab`                                                                 |
| `bling/sys/materials/components/keyboards/dark/vibrant-secondary`   | `#999999 (LINEAR_DODGE)`                                                    | `#999999 (LINEAR_DODGE)`                                                    |
| `bling/sys/materials/components/keyboards/dark/vibrant-tertiary`    | `#404040 (LINEAR_DODGE)`                                                    | `#404040 (LINEAR_DODGE)`                                                    |
| `bling/sys/materials/components/keyboards/light/accent-blue`        | `#0088ff`                                                                   | `#0088ff`                                                                   |
| `bling/sys/materials/components/keyboards/light/accent-white`       | `#ffffff`                                                                   | `#ffffff`                                                                   |
| `bling/sys/materials/components/keyboards/light/fill`               | `#595959 (LINEAR_DODGE)`                                                    | `#595959 (LINEAR_DODGE)`                                                    |
| `bling/sys/materials/components/keyboards/light/primary`            | `#141414 (LINEAR_BURN)`                                                     | `#141414 (LINEAR_BURN)`                                                     |
| `bling/sys/materials/components/keyboards/light/secondary`          | `#b3b3b3`                                                                   | `#b3b3b3`                                                                   |
| `bling/sys/materials/components/keyboards/light/vibrant-primary`    | `#333333 (LINEAR_BURN)`                                                     | `#333333 (LINEAR_BURN)`                                                     |
| `bling/sys/materials/components/keyboards/light/vibrant-quaternary` | `#222b59a1`                                                                 | `#222b59a1`                                                                 |
| `bling/sys/materials/components/keyboards/light/vibrant-secondary`  | `#999999`                                                                   | `#999999`                                                                   |
| `bling/sys/materials/components/keyboards/light/vibrant-tertiary`   | `#bfbfbf`                                                                   | `#bfbfbf`                                                                   |
| `bling/sys/materials/components/status-bar/menu-item/selected-bg`   | `#7f92a3 (SCREEN)`                                                          | `#7f92a3 (SCREEN)`                                                          |
| `bling/sys/materials/liquid-glass/dark/clear`                       | `#ffffff12 (SCREEN)`                                                        | `#ffffff12 (SCREEN)`                                                        |
| `bling/sys/materials/liquid-glass/dark/clear-s`                     | `#cccccc80 (COLOR_BURN); #00000099; #ffffff0f (LINEAR_BURN)`                | `#cccccc80 (COLOR_BURN); #00000099; #ffffff0f (LINEAR_BURN)`                |
| `bling/sys/materials/liquid-glass/dark/primary-blue`                | `#ffffff80; #ffffff (SATURATION); #999999 (OVERLAY); #299fff (OVERLAY)`     | `#ffffff80; #ffffff (SATURATION); #999999 (OVERLAY); #299fff (OVERLAY)`     |
| `bling/sys/materials/liquid-glass/dark/red`                         | `#ffffff80; #ffffff (SATURATION); #999999 (OVERLAY); #ff4245 (OVERLAY)`     | `#ffffff80; #ffffff (SATURATION); #999999 (OVERLAY); #ff4245 (OVERLAY)`     |
| `bling/sys/materials/liquid-glass/dark/regular`                     | `#cccccc (COLOR_BURN); #00000099; #ffffff0f`                                | `#cccccc (COLOR_BURN); #00000099; #ffffff0f`                                |
| `bling/sys/materials/liquid-glass/dark/shadow-m`                    | `#0000001a (HARD_LIGHT)`                                                    | `#0000001a (HARD_LIGHT)`                                                    |
| `bling/sys/materials/liquid-glass/dark/shadow-s`                    | `#ffffff0d (HARD_LIGHT)`                                                    | `#ffffff0d (HARD_LIGHT)`                                                    |
| `bling/sys/materials/liquid-glass/light/clear`                      | `#ffffff12 (SCREEN)`                                                        | `#ffffff12 (SCREEN)`                                                        |
| `bling/sys/materials/liquid-glass/light/clear-s`                    | `#333333 (COLOR_DODGE); #ffffff80; #f7f7f780 (LINEAR_BURN)`                 | `#333333 (COLOR_DODGE); #ffffff80; #f7f7f780 (LINEAR_BURN)`                 |
| `bling/sys/materials/liquid-glass/light/primary-blue`               | `#ffffff80; #ffffff (SATURATION); #999999 (OVERLAY); #0077ff (LINEAR_BURN)` | `#ffffff80; #ffffff (SATURATION); #999999 (OVERLAY); #0077ff (LINEAR_BURN)` |
| `bling/sys/materials/liquid-glass/light/red`                        | `#ffffff80; #ffffff (SATURATION); #999999 (OVERLAY); #ff0000 (LINEAR_BURN)` | `#ffffff80; #ffffff (SATURATION); #999999 (OVERLAY); #ff0000 (LINEAR_BURN)` |
| `bling/sys/materials/liquid-glass/light/regular`                    | `#262626 (COLOR_DODGE); #f5f5f599`                                          | `#262626 (COLOR_DODGE); #f5f5f599`                                          |
| `bling/sys/materials/liquid-glass/light/shadow-m`                   | `#00000014 (HARD_LIGHT)`                                                    | `#00000014 (HARD_LIGHT)`                                                    |
| `bling/sys/materials/liquid-glass/light/shadow-s`                   | `#0000003d (HARD_LIGHT)`                                                    | `#0000003d (HARD_LIGHT)`                                                    |
| `bling/sys/materials/standard/Light/chrome`                         | `#ffffffbf (HARD_LIGHT)`                                                    | `#ffffffbf (HARD_LIGHT)`                                                    |
| `bling/sys/materials/standard/Light/chrome-inverse`                 | `#ffffffbf (HARD_LIGHT)`                                                    | `#ffffffbf (HARD_LIGHT)`                                                    |
| `bling/sys/materials/standard/Light/regular`                        | `#ffffff40 (LINEAR_DODGE); #ffffff99 (COLOR_DODGE)`                         | `#ffffff40 (LINEAR_DODGE); #ffffff99 (COLOR_DODGE)`                         |
| `bling/sys/materials/standard/Light/thick`                          | `#ffffff57 (LINEAR_DODGE); #ffffffd6 (COLOR_DODGE)`                         | `#ffffff57 (LINEAR_DODGE); #ffffffd6 (COLOR_DODGE)`                         |
| `bling/sys/materials/standard/Light/thin`                           | `#ffffff0d; #ffffff66 (COLOR_DODGE)`                                        | `#ffffff0d; #ffffff66 (COLOR_DODGE)`                                        |
| `bling/sys/materials/standard/Light/ultrathin`                      | `#ffffff12; #ffffff08 (COLOR_DODGE)`                                        | `#ffffff12; #ffffff08 (COLOR_DODGE)`                                        |
| `bling/sys/materials/standard/dark/chrome`                          | `#1c1c1ce5; #7c7c7c (OVERLAY)`                                              | `#1c1c1ce5; #7c7c7c (OVERLAY)`                                              |
| `bling/sys/materials/standard/dark/chrome-inverse`                  | `#1c1c1cb2; #7c7c7c (OVERLAY)`                                              | `#1c1c1cb2; #7c7c7c (OVERLAY)`                                              |
| `bling/sys/materials/standard/dark/regular`                         | `#00000069`                                                                 | `#00000069`                                                                 |
| `bling/sys/materials/standard/dark/thick`                           | `#00000099`                                                                 | `#00000099`                                                                 |
| `bling/sys/materials/standard/dark/thin`                            | `#00000042`                                                                 | `#00000042`                                                                 |
| `bling/sys/materials/standard/dark/ultrathin`                       | `#00000008`                                                                 | `#00000008`                                                                 |
