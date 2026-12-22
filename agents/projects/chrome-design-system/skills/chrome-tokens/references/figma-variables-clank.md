# Chrome Android (Clank) Design Kit - Variable Definitions

This document catalogs all **402 baseline-scoped Chrome Android (Clank) design
tokens** defined in the
[**Chrome Android (Clank) Design Kit**](https://www.figma.com/design/PQmS9rgYHrRTXaLTy0u0O2/Chrome-Android--Clank--Design-Kit)
Figma file (file key `PQmS9rgYHrRTXaLTy0u0O2`): **388 variables** (`151`
`Baseline`, `15` `Static colors`, `5` `Tab groups`, `116` `baseline/*`
`Reference colors`, and `101` `System styles`), plus **9 text styles** and **5
effect styles**.

The variables are organized into Figma collections and variable path groups for
easy reference and implementation on Android (Clank). See
[tokens_clank.md](./tokens_clank.md) for their Chromium Android equivalents and
dark mode values.

> [!NOTE] Synced from the live Figma file on 2026-12-16. Scope covers baseline
> Clank tokens (`Baseline`, `Static colors`, `Tab groups`, `baseline/*`
> reference colors, `System styles`, and local styles). The `Green Theme` and
> `Peony Theme` extended collections and `themed/{green,peony}/*` reference
> colors are excluded.

- **Color values** are from the `Light` mode of the `Baseline` collection (and
  default `purple-light` mode of `Tab groups`), with variable aliases and
  opacity modifiers resolved.
- **Deprecated / cautionary tokens** prefixed with `❌` or `⚠️` in Figma are kept
  verbatim from the `Baseline` collection for completeness; do not use `❌`
  tokens in new UI.

## Summary Table of Contents

- [1. Colors](#1_colors) (`287` entries)
  - [clank/sys/color](#clank_sys_color) (`20`)
  - [clank/sys/state_layer](#clank_sys_state_layer) (`27`)
  - [theme](#theme) (`1`)
  - [clank/macro/bottom_sheets](#clank_macro_bottom_sheets) (`3`)
  - [clank/macro/chips](#clank_macro_chips) (`11`)
  - [clank/macro/contextual_page](#clank_macro_contextual_page) (`1`)
  - [clank/macro/dialog](#clank_macro_dialog) (`2`)
  - [clank/macro/dialog_tablet](#clank_macro_dialog_tablet) (`1`)
  - [clank/macro/divider](#clank_macro_divider) (`1`)
  - [clank/macro/drag_handlebar](#clank_macro_drag_handlebar) (`1`)
  - [clank/macro/error](#clank_macro_error) (`1`)
  - [clank/macro/feed](#clank_macro_feed) (`1`)
  - [clank/macro/google_logo](#clank_macro_google_logo) (`5`)
  - [clank/macro/illo](#clank_macro_illo) (`6`)
  - [clank/macro/interstitials](#clank_macro_interstitials) (`1`)
  - [clank/macro/iph](#clank_macro_iph) (`1`)
  - [clank/macro/keyboard_accessory](#clank_macro_keyboard_accessory) (`3`)
  - [clank/macro/list_items](#clank_macro_list_items) (`1`)
  - [clank/macro/main_surfaces](#clank_macro_main_surfaces) (`1`)
  - [clank/macro/menu_icon_button](#clank_macro_menu_icon_button) (`1`)
  - [clank/macro/messages](#clank_macro_messages) (`2`)
  - [clank/macro/ntp_start](#clank_macro_ntp_start) (`8`)
  - [clank/macro/omnibox](#clank_macro_omnibox) (`2`)
  - [clank/macro/price_indicator](#clank_macro_price_indicator) (`1`)
  - [clank/macro/search](#clank_macro_search) (`1`)
  - [clank/macro/success](#clank_macro_success) (`1`)
  - [clank/macro/tab_groups](#clank_macro_tab_groups) (`36`)
  - [clank/macro/tab_strip_tablet](#clank_macro_tab_strip_tablet) (`7`)
  - [clank/macro/toolbar_mobile](#clank_macro_toolbar_mobile) (`4`)
  - [clank/sys/static](#clank_sys_static) (`15`)
  - [Tab groups (default purple mode)](#tab-groups_default-purple-mode) (`5`)
  - [baseline/error](#baseline_error) (`3`)
  - [baseline/google_brand_colors](#baseline_google_brand_colors) (`5`)
  - [baseline/neutral](#baseline_neutral) (`6`)
  - [baseline/neutral_variant](#baseline_neutral_variant) (`6`)
  - [baseline/primary](#baseline_primary) (`6`)
  - [baseline/secondary](#baseline_secondary) (`3`)
  - [baseline/surfaces](#baseline_surfaces) (`10`)
  - [baseline/tab_strip_themes](#baseline_tab_strip_themes) (`72`)
  - [baseline/tertiary](#baseline_tertiary) (`5`)
- [2. Clank Typography](#2_clank-typography) (`26` entries)
  - [clank/font/font_family](#clank_font_font_family) (`2`)
  - [clank/font/font_size](#clank_font_font_size) (`7`)
  - [clank/font/font_weight](#clank_font_font_weight) (`3`)
  - [clank/font/letter_spacing](#clank_font_letter_spacing) (`7`)
  - [clank/font/line_height](#clank_font_line_height) (`7`)
- [3. Shape](#3_shape) (`35` entries)
  - [clank/shape/corner_radius](#clank_shape_corner_radius) (`17`)
  - [clank/shape/spacing](#clank_shape_spacing) (`18`)
- [4. Elevation](#4_elevation) (`40` entries)
  - [clank/elevation/bottom_sheets](#clank_elevation_bottom_sheets) (`10`)
  - [clank/elevation/messages_high](#clank_elevation_messages_high) (`10`)
  - [clank/elevation/messages_low](#clank_elevation_messages_low) (`10`)
  - [clank/elevation/toolbar](#clank_elevation_toolbar) (`10`)
- [5. Styles](#5_styles) (`14` entries)
  - [Text Styles](#text-styles) (`9`)
  - [Effect Styles](#effect-styles) (`5`)

______________________________________________________________________

## 1. Colors

Variables from the `Baseline` (`151`), `Static colors` (`15`), `Tab groups`
(`5`), and baseline `Reference colors` (`116`) collections (`287` total). The
`Green Theme` and `Peony Theme` collections and `themed/{green,peony}/*`
reference variables are excluded to match Desktop's baseline-only scope.

### clank/sys/color

| Variable Name                               | Value / Definition | Preview   |
| :------------------------------------------ | :----------------- | :-------- |
| `clank/sys/color/error`                     | `#b3261e`          | `#b3261e` |
| `clank/sys/color/onError, oe`               | `#ffffff`          | `#ffffff` |
| `clank/sys/color/onPrimary, op`             | `#ffffff`          | `#ffffff` |
| `clank/sys/color/onPrimaryContainer, opc`   | `#0842a0`          | `#0842a0` |
| `clank/sys/color/onSecondaryContainer, osc` | `#004a77`          | `#004a77` |
| `clank/sys/color/onSurface, os`             | `#1f1f1f`          | `#1f1f1f` |
| `clank/sys/color/onSurfaceInverse, osi`     | `#f2f2f2`          | `#f2f2f2` |
| `clank/sys/color/onSurfaceVariant, osv`     | `#444746`          | `#444746` |
| `clank/sys/color/outline`                   | `#747775`          | `#747775` |
| `clank/sys/color/outlineVariant, ov`        | `#c4c7c5`          | `#c4c7c5` |
| `clank/sys/color/primary`                   | `#0b57d0`          | `#0b57d0` |
| `clank/sys/color/primaryContainer, pc`      | `#d3e3fd`          | `#d3e3fd` |
| `clank/sys/color/sBright, sb`               | `#ffffff`          | `#ffffff` |
| `clank/sys/color/sContainer, sc`            | `#f0f4f9`          | `#f0f4f9` |
| `clank/sys/color/sContainerHigh, sch`       | `#e9eef6`          | `#e9eef6` |
| `clank/sys/color/sContainerHighest, schh`   | `#dde3ea`          | `#dde3ea` |
| `clank/sys/color/sContainerLow, scl`        | `#f8fafd`          | `#f8fafd` |
| `clank/sys/color/sInverse, si`              | `#303030`          | `#303030` |
| `clank/sys/color/secondaryContainer, sc`    | `#c2e7ff`          | `#c2e7ff` |
| `clank/sys/color/surface`                   | `#ffffff`          | `#ffffff` |

### clank/sys/state_layer

| Variable Name                                    | Value / Definition | Preview     |
| :----------------------------------------------- | :----------------- | :---------- |
| `clank/sys/state_layer/onPrimary_12%`            | `#ffffff1f`        | `#ffffff1f` |
| `clank/sys/state_layer/onPrimary_8%`             | `#ffffff14`        | `#ffffff14` |
| `clank/sys/state_layer/onSecondaryContainer_10%` | `#004a771a`        | `#004a771a` |
| `clank/sys/state_layer/onSecondaryContainer_8%`  | `#004a7714`        | `#004a7714` |
| `clank/sys/state_layer/onSurface_10%`            | `#1f1f1f1a`        | `#1f1f1f1a` |
| `clank/sys/state_layer/onSurface_12%`            | `#1f1f1f1f`        | `#1f1f1f1f` |
| `clank/sys/state_layer/onSurface_16%`            | `#1f1f1f29`        | `#1f1f1f29` |
| `clank/sys/state_layer/onSurface_20%`            | `#1f1f1f33`        | `#1f1f1f33` |
| `clank/sys/state_layer/onSurface_24%`            | `#1f1f1f3d`        | `#1f1f1f3d` |
| `clank/sys/state_layer/onSurface_38%`            | `#1f1f1f61`        | `#1f1f1f61` |
| `clank/sys/state_layer/onSurface_8%`             | `#1f1f1f14`        | `#1f1f1f14` |
| `clank/sys/state_layer/primary_0%`               | `#0b57d000`        | `#0b57d000` |
| `clank/sys/state_layer/primary_10%`              | `#0b57d01a`        | `#0b57d01a` |
| `clank/sys/state_layer/primary_12%`              | `#0b57d01f`        | `#0b57d01f` |
| `clank/sys/state_layer/primary_15%`              | `#0b57d026`        | `#0b57d026` |
| `clank/sys/state_layer/primary_20%`              | `#0b57d033`        | `#0b57d033` |
| `clank/sys/state_layer/primary_30%`              | `#0b57d04d`        | `#0b57d04d` |
| `clank/sys/state_layer/primary_4%`               | `#0b57d00a`        | `#0b57d00a` |
| `clank/sys/state_layer/primary_8%`               | `#0b57d014`        | `#0b57d014` |
| `clank/sys/state_layer/sContainerHighest_0%`     | `#e9eef600`        | `#e9eef600` |
| `clank/sys/state_layer/sContainerHighest_10%`    | `#e9eef61a`        | `#e9eef61a` |
| `clank/sys/state_layer/❌ sBright_0%`            | `#ffffff00`        | `#ffffff00` |
| `clank/sys/state_layer/❌ surface_0%`            | `#ffffff00`        | `#ffffff00` |
| `clank/sys/state_layer/❌ surface_10%`           | `#ffffff1a`        | `#ffffff1a` |
| `clank/sys/state_layer/❌ surface_15%`           | `#ffffff26`        | `#ffffff26` |
| `clank/sys/state_layer/❌ surface_20%`           | `#ffffff33`        | `#ffffff33` |
| `clank/sys/state_layer/❌ surface_8%`            | `#ffffff14`        | `#ffffff14` |

### theme

| Variable Name | Value / Definition | Preview |
| :------------ | :----------------- | :------ |
| `theme`       | `light`            | —       |

### clank/macro/bottom_sheets

| Variable Name                                                  | Value / Definition | Preview     |
| :------------------------------------------------------------- | :----------------- | :---------- |
| `clank/macro/bottom_sheets/bottom_sheet_bg_color`              | `#ffffff`          | `#ffffff`   |
| `clank/macro/bottom_sheets/⚠️ bottom_sheet_effect_end_color`   | `#25272b2b`        | `#25272b2b` |
| `clank/macro/bottom_sheets/⚠️ bottom_sheet_effect_start_color` | `#25272b1f`        | `#25272b1f` |

### clank/macro/chips

| Variable Name                               | Value / Definition | Preview     |
| :------------------------------------------ | :----------------- | :---------- |
| `clank/macro/chips/chips_dragged`           | `#44474629`        | `#44474629` |
| `clank/macro/chips/chips_focused`           | `#4447461f`        | `#4447461f` |
| `clank/macro/chips/chips_hovered`           | `#44474614`        | `#44474614` |
| `clank/macro/chips/chips_outline`           | `#747775cc`        | `#747775cc` |
| `clank/macro/chips/chips_outline_disabled`  | `#7477751f`        | `#7477751f` |
| `clank/macro/chips/chips_pressed`           | `#4447461f`        | `#4447461f` |
| `clank/macro/chips/chips_selected_disabled` | `#1f1f1f1f`        | `#1f1f1f1f` |
| `clank/macro/chips/chips_selected_dragged`  | `#004a7729`        | `#004a7729` |
| `clank/macro/chips/chips_selected_focused`  | `#004a771f`        | `#004a771f` |
| `clank/macro/chips/chips_selected_hovered`  | `#004a7714`        | `#004a7714` |
| `clank/macro/chips/chips_selected_pressed`  | `#004a771f`        | `#004a771f` |

### clank/macro/contextual_page

| Variable Name                                               | Value / Definition | Preview   |
| :---------------------------------------------------------- | :----------------- | :-------- |
| `clank/macro/contextual_page/contextual_page_content_color` | `#1f1f1f`          | `#1f1f1f` |

### clank/macro/dialog

| Variable Name                                  | Value / Definition | Preview   |
| :--------------------------------------------- | :----------------- | :-------- |
| `clank/macro/dialog/dialog_bg_color`           | `#ffffff`          | `#ffffff` |
| `clank/macro/dialog/tab_group_dialog_bg_color` | `#ffffff`          | `#ffffff` |

### clank/macro/dialog_tablet

| Variable Name                                      | Value / Definition | Preview   |
| :------------------------------------------------- | :----------------- | :-------- |
| `clank/macro/dialog_tablet/dialog_tablet_bg_color` | `#ffffff`          | `#ffffff` |

### clank/macro/divider

| Variable Name                       | Value / Definition | Preview   |
| :---------------------------------- | :----------------- | :-------- |
| `clank/macro/divider/divider_color` | `#dde3ea`          | `#dde3ea` |

### clank/macro/drag_handlebar

| Variable Name                                  | Value / Definition | Preview   |
| :--------------------------------------------- | :----------------- | :-------- |
| `clank/macro/drag_handlebar/drag_handle_color` | `#dde3ea`          | `#dde3ea` |

### clank/macro/error

| Variable Name                         | Value / Definition | Preview   |
| :------------------------------------ | :----------------- | :-------- |
| `clank/macro/error/default_red_color` | `#b3261e`          | `#b3261e` |

### clank/macro/feed

| Variable Name                          | Value / Definition | Preview   |
| :------------------------------------- | :----------------- | :-------- |
| `clank/macro/feed/ntp_module_bg_color` | `#ffffff`          | `#ffffff` |

### clank/macro/google_logo

| Variable Name                           | Value / Definition | Preview   |
| :-------------------------------------- | :----------------- | :-------- |
| `clank/macro/google_logo/google_blue`   | `#4285f4`          | `#4285f4` |
| `clank/macro/google_logo/google_green`  | `#34a853`          | `#34a853` |
| `clank/macro/google_logo/google_grey`   | `#5f6368`          | `#5f6368` |
| `clank/macro/google_logo/google_red`    | `#ea4335`          | `#ea4335` |
| `clank/macro/google_logo/google_yellow` | `#fbbc04`          | `#fbbc04` |

### clank/macro/illo

| Variable Name                        | Value / Definition | Preview   |
| :----------------------------------- | :----------------- | :-------- |
| `clank/macro/illo/illo_primary_high` | `#4c8df6`          | `#4c8df6` |
| `clank/macro/illo/illo_primary_low`  | `#a8c7fa`          | `#a8c7fa` |
| `clank/macro/illo/illo_primary_max`  | `#0b57d0`          | `#0b57d0` |
| `clank/macro/illo/illo_primary_mid`  | `#7cacf8`          | `#7cacf8` |
| `clank/macro/illo/illo_primary_min`  | `#d3e3fd`          | `#d3e3fd` |
| `clank/macro/illo/illo_tertiary_low` | `#6dd58c`          | `#6dd58c` |

### clank/macro/interstitials

| Variable Name                                      | Value / Definition | Preview   |
| :------------------------------------------------- | :----------------- | :-------- |
| `clank/macro/interstitials/interstitials_bg_color` | `#ffffff`          | `#ffffff` |

### clank/macro/iph

| Variable Name                         | Value / Definition | Preview   |
| :------------------------------------ | :----------------- | :-------- |
| `clank/macro/iph/iph_highlight_color` | `#0b57d0`          | `#0b57d0` |

### clank/macro/keyboard_accessory

| Variable Name                                                        | Value / Definition | Preview     |
| :------------------------------------------------------------------- | :----------------- | :---------- |
| `clank/macro/keyboard_accessory/autofill_suggestion_outline`         | `#747775b3`        | `#747775b3` |
| `clank/macro/keyboard_accessory/keyboard_accessory_fade_end_color`   | `#ffffff`          | `#ffffff`   |
| `clank/macro/keyboard_accessory/keyboard_accessory_fade_start_color` | `#ffffff`          | `#ffffff`   |

### clank/macro/list_items

| Variable Name                                       | Value / Definition | Preview   |
| :-------------------------------------------------- | :----------------- | :-------- |
| `clank/macro/list_items/search_suggestion_bg_color` | `#ffffff`          | `#ffffff` |

### clank/macro/main_surfaces

| Variable Name                                            | Value / Definition | Preview   |
| :------------------------------------------------------- | :----------------- | :-------- |
| `clank/macro/main_surfaces/main_screen_variant_bg_color` | `#f0f4f9`          | `#f0f4f9` |

### clank/macro/menu_icon_button

| Variable Name                                            | Value / Definition | Preview   |
| :------------------------------------------------------- | :----------------- | :-------- |
| `clank/macro/menu_icon_button/menu_icon_button_bg_color` | `#f0f4f9`          | `#f0f4f9` |

### clank/macro/messages

| Variable Name                                        | Value / Definition | Preview     |
| :--------------------------------------------------- | :----------------- | :---------- |
| `clank/macro/messages/messages_bg_color`             | `#ffffff`          | `#ffffff`   |
| `clank/macro/messages/⚠️ messages_icon_button_state` | `#3c40431a`        | `#3c40431a` |

### clank/macro/ntp_start

| Variable Name                                           | Value / Definition | Preview     |
| :------------------------------------------------------ | :----------------- | :---------- |
| `clank/macro/ntp_start/feed_header_bg_color`            | `#f0f4f9`          | `#f0f4f9`   |
| `clank/macro/ntp_start/feed_header_selected_bg_color`   | `#0b57d026`        | `#0b57d026` |
| `clank/macro/ntp_start/mvt_bg_color`                    | `#f0f4f9`          | `#f0f4f9`   |
| `clank/macro/ntp_start/ntp_bg_color`                    | `#e9eef6`          | `#e9eef6`   |
| `clank/macro/ntp_start/ntp_fakebox_bg_color`            | `#e9eef6`          | `#e9eef6`   |
| `clank/macro/ntp_start/ntp_module_bg_color`             | `#ffffff`          | `#ffffff`   |
| `clank/macro/ntp_start/ntp_module_placeholder_bg_color` | `#f0f4f9`          | `#f0f4f9`   |
| `clank/macro/ntp_start/price_indicator_text_grey_color` | `#444746`          | `#444746`   |

### clank/macro/omnibox

| Variable Name                                  | Value / Definition | Preview   |
| :--------------------------------------------- | :----------------- | :-------- |
| `clank/macro/omnibox/omnibox_bg_color`         | `#e9eef6`          | `#e9eef6` |
| `clank/macro/omnibox/omnibox_focused_bg_color` | `#ffffff`          | `#ffffff` |

### clank/macro/price_indicator

| Variable Name                                          | Value / Definition | Preview   |
| :----------------------------------------------------- | :----------------- | :-------- |
| `clank/macro/price_indicator/price_indicator_bg_color` | `#c4eed0`          | `#c4eed0` |

### clank/macro/search

| Variable Name                        | Value / Definition | Preview   |
| :----------------------------------- | :----------------- | :-------- |
| `clank/macro/search/search_bg_color` | `#f0f4f9`          | `#f0f4f9` |

### clank/macro/success

| Variable Name                             | Value / Definition | Preview   |
| :---------------------------------------- | :----------------- | :-------- |
| `clank/macro/success/default_green_color` | `#146c2e`          | `#146c2e` |

### clank/macro/tab_groups

| Variable Name                                            | Value / Definition | Preview   |
| :------------------------------------------------------- | :----------------- | :-------- |
| `clank/macro/tab_groups/blue/gtsContainerBg`             | `#c8d3ff`          | `#c8d3ff` |
| `clank/macro/tab_groups/blue/gtsPlaceholderContainer`    | `#dbe1ff`          | `#dbe1ff` |
| `clank/macro/tab_groups/blue/tabStrip`                   | `#325ccd`          | `#325ccd` |
| `clank/macro/tab_groups/blue/tabStripText`               | `#eff0ff`          | `#eff0ff` |
| `clank/macro/tab_groups/cyan/gtsContainerBg`             | `#88e3eb`          | `#88e3eb` |
| `clank/macro/tab_groups/cyan/gtsPlaceholderContainer`    | `#97f1fa`          | `#97f1fa` |
| `clank/macro/tab_groups/cyan/tabStrip`                   | `#057c84`          | `#057c84` |
| `clank/macro/tab_groups/cyan/tabStripText`               | `#c7faff`          | `#c7faff` |
| `clank/macro/tab_groups/green/gtsContainerBg`            | `#8fe89a`          | `#8fe89a` |
| `clank/macro/tab_groups/green/gtsPlaceholderContainer`   | `#9cf7a7`          | `#9cf7a7` |
| `clank/macro/tab_groups/green/tabStrip`                  | `#1a7736`          | `#1a7736` |
| `clank/macro/tab_groups/green/tabStripText`              | `#c6ffc7`          | `#c6ffc7` |
| `clank/macro/tab_groups/grey/gtsContainerBg`             | `#d0d5dd`          | `#d0d5dd` |
| `clank/macro/tab_groups/grey/gtsPlaceholderContainer`    | `#edf1f9`          | `#edf1f9` |
| `clank/macro/tab_groups/grey/tabStrip`                   | `#5a5f66`          | `#5a5f66` |
| `clank/macro/tab_groups/grey/tabStripText`               | `#edf1f9`          | `#edf1f9` |
| `clank/macro/tab_groups/lime/gtsContainerBg`             | `#c9df6b`          | `#c9df6b` |
| `clank/macro/tab_groups/lime/gtsPlaceholderContainer`    | `#d7ed78`          | `#d7ed78` |
| `clank/macro/tab_groups/lime/tabStrip`                   | `#637505`          | `#637505` |
| `clank/macro/tab_groups/lime/tabStripText`               | `#e5fb84`          | `#e5fb84` |
| `clank/macro/tab_groups/magenta/gtsContainerBg`          | `#ffc3e8`          | `#ffc3e8` |
| `clank/macro/tab_groups/magenta/gtsPlaceholderContainer` | `#ffd8ee`          | `#ffd8ee` |
| `clank/macro/tab_groups/magenta/tabStrip`                | `#cc06ab`          | `#cc06ab` |
| `clank/macro/tab_groups/magenta/tabStripText`            | `#ffecf4`          | `#ffecf4` |
| `clank/macro/tab_groups/orange/gtsContainerBg`           | `#ffcd71`          | `#ffcd71` |
| `clank/macro/tab_groups/orange/gtsPlaceholderContainer`  | `#ffdea7`          | `#ffdea7` |
| `clank/macro/tab_groups/orange/tabStrip`                 | `#cc4e00`          | `#cc4e00` |
| `clank/macro/tab_groups/orange/tabStripText`             | `#ffeed8`          | `#ffeed8` |
| `clank/macro/tab_groups/purple/gtsContainerBg`           | `#e0cbff`          | `#e0cbff` |
| `clank/macro/tab_groups/purple/gtsPlaceholderContainer`  | `#ecdcff`          | `#ecdcff` |
| `clank/macro/tab_groups/purple/tabStrip`                 | `#7c31e6`          | `#7c31e6` |
| `clank/macro/tab_groups/purple/tabStripText`             | `#f7edff`          | `#f7edff` |
| `clank/macro/tab_groups/red/gtsContainerBg`              | `#ffc7c1`          | `#ffc7c1` |
| `clank/macro/tab_groups/red/gtsPlaceholderContainer`     | `#ffdad6`          | `#ffdad6` |
| `clank/macro/tab_groups/red/tabStrip`                    | `#df000c`          | `#df000c` |
| `clank/macro/tab_groups/red/tabStripText`                | `#ffedea`          | `#ffedea` |

### clank/macro/tab_strip_tablet

| Variable Name                                                        | Value / Definition | Preview     |
| :------------------------------------------------------------------- | :----------------- | :---------- |
| `clank/macro/tab_strip_tablet/tab_strip_divider_color`               | `#0b57d04d`        | `#0b57d04d` |
| `clank/macro/tab_strip_tablet/tab_strip_fade_end_color`              | `#dde3ea00`        | `#dde3ea00` |
| `clank/macro/tab_strip_tablet/tab_strip_fade_overscroll_end_color`   | `#dde3ea00`        | `#dde3ea00` |
| `clank/macro/tab_strip_tablet/tab_strip_fade_overscroll_start_color` | `#dde3ea`          | `#dde3ea`   |
| `clank/macro/tab_strip_tablet/tab_strip_fade_start_color`            | `#dde3ea`          | `#dde3ea`   |
| `clank/macro/tab_strip_tablet/tab_strip_selected_fade_end_color`     | `#ffffff`          | `#ffffff`   |
| `clank/macro/tab_strip_tablet/tab_strip_selected_fade_start_color`   | `#ffffff00`        | `#ffffff00` |

### clank/macro/toolbar_mobile

| Variable Name                                             | Value / Definition | Preview   |
| :-------------------------------------------------------- | :----------------- | :-------- |
| `clank/macro/toolbar_mobile/toolbar_focused_bg_color`     | `#f0f4f9`          | `#f0f4f9` |
| `clank/macro/toolbar_mobile/toolbar_icon_bg_color`        | `#ffffff`          | `#ffffff` |
| `clank/macro/toolbar_mobile/toolbar_malicious_bg_color`   | `#b3261e`          | `#b3261e` |
| `clank/macro/toolbar_mobile/toolbar_malicious_icon_color` | `#ffffff`          | `#ffffff` |

### clank/sys/static

| Variable Name                    | Value / Definition | Preview     |
| :------------------------------- | :----------------- | :---------- |
| `clank/sys/static/black`         | `#000000`          | `#000000`   |
| `clank/sys/static/error40`       | `#b3261e`          | `#b3261e`   |
| `clank/sys/static/error80`       | `#f2b8b5`          | `#f2b8b5`   |
| `clank/sys/static/googleBlue`    | `#4285f4`          | `#4285f4`   |
| `clank/sys/static/googleGreen`   | `#34a853`          | `#34a853`   |
| `clank/sys/static/googleRed`     | `#ea4335`          | `#ea4335`   |
| `clank/sys/static/googleYellow`  | `#fbbc04`          | `#fbbc04`   |
| `clank/sys/static/primary40`     | `#0b57d0`          | `#0b57d0`   |
| `clank/sys/static/scrim`         | `#000000a6`        | `#000000a6` |
| `clank/sys/static/secondary90`   | `#c2e7ff`          | `#c2e7ff`   |
| `clank/sys/static/shadow`        | `#000000`          | `#000000`   |
| `clank/sys/static/talkbackColor` | `#00ac19`          | `#00ac19`   |
| `clank/sys/static/tertiary40`    | `#146c2e`          | `#146c2e`   |
| `clank/sys/static/tertiary80`    | `#6dd58c`          | `#6dd58c`   |
| `clank/sys/static/white`         | `#ffffff`          | `#ffffff`   |

### Tab groups (default purple mode)

| Variable Name             | Value / Definition | Preview   |
| :------------------------ | :----------------- | :-------- |
| `tabStrip`                | `#7c31e6`          | `#7c31e6` |
| `tabStripText`            | `#f7edff`          | `#f7edff` |
| `gtsContainerBg`          | `#e0cbff`          | `#e0cbff` |
| `gtsPlaceholderContainer` | `#ecdcff`          | `#ecdcff` |
| `gtsTabGroupText`         | `#270057`          | `#270057` |

### baseline/error

| Variable Name            | Value / Definition | Preview   |
| :----------------------- | :----------------- | :-------- |
| `baseline/error/error10` | `#370906`          | `#370906` |
| `baseline/error/error40` | `#b3261e`          | `#b3261e` |
| `baseline/error/error80` | `#f2b8b5`          | `#f2b8b5` |

### baseline/google_brand_colors

| Variable Name                         | Value / Definition | Preview   |
| :------------------------------------ | :----------------- | :-------- |
| `baseline/google_brand_colors/blue`   | `#4285f4`          | `#4285f4` |
| `baseline/google_brand_colors/green`  | `#34a853`          | `#34a853` |
| `baseline/google_brand_colors/grey`   | `#5f6368`          | `#5f6368` |
| `baseline/google_brand_colors/red`    | `#ea4335`          | `#ea4335` |
| `baseline/google_brand_colors/yellow` | `#fbbc04`          | `#fbbc04` |

### baseline/neutral

| Variable Name                 | Value / Definition | Preview   |
| :---------------------------- | :----------------- | :-------- |
| `baseline/neutral/neutral0`   | `#000000`          | `#000000` |
| `baseline/neutral/neutral10`  | `#1f1f1f`          | `#1f1f1f` |
| `baseline/neutral/neutral100` | `#ffffff`          | `#ffffff` |
| `baseline/neutral/neutral20`  | `#303030`          | `#303030` |
| `baseline/neutral/neutral90`  | `#e3e3e3`          | `#e3e3e3` |
| `baseline/neutral/neutral95`  | `#f2f2f2`          | `#f2f2f2` |

### baseline/neutral_variant

| Variable Name                               | Value / Definition | Preview   |
| :------------------------------------------ | :----------------- | :-------- |
| `baseline/neutral_variant/neutralVariant20` | `#25272b`          | `#25272b` |
| `baseline/neutral_variant/neutralVariant30` | `#444746`          | `#444746` |
| `baseline/neutral_variant/neutralVariant50` | `#747775`          | `#747775` |
| `baseline/neutral_variant/neutralVariant60` | `#8e918f`          | `#8e918f` |
| `baseline/neutral_variant/neutralVariant80` | `#c4c7c5`          | `#c4c7c5` |
| `baseline/neutral_variant/neutralVariant90` | `#e1e3e1`          | `#e1e3e1` |

### baseline/primary

| Variable Name                | Value / Definition | Preview   |
| :--------------------------- | :----------------- | :-------- |
| `baseline/primary/primary10` | `#041e49`          | `#041e49` |
| `baseline/primary/primary20` | `#062e6f`          | `#062e6f` |
| `baseline/primary/primary30` | `#0842a0`          | `#0842a0` |
| `baseline/primary/primary40` | `#0b57d0`          | `#0b57d0` |
| `baseline/primary/primary80` | `#a8c7fa`          | `#a8c7fa` |
| `baseline/primary/primary90` | `#d3e3fd`          | `#d3e3fd` |

### baseline/secondary

| Variable Name                    | Value / Definition | Preview   |
| :------------------------------- | :----------------- | :-------- |
| `baseline/secondary/secondary10` | `#001d35`          | `#001d35` |
| `baseline/secondary/secondary30` | `#004a77`          | `#004a77` |
| `baseline/secondary/secondary90` | `#c2e7ff`          | `#c2e7ff` |

### baseline/surfaces

| Variable Name                 | Value / Definition | Preview   |
| :---------------------------- | :----------------- | :-------- |
| `baseline/surfaces/surface10` | `#131314`          | `#131314` |
| `baseline/surfaces/surface20` | `#1b1b1b`          | `#1b1b1b` |
| `baseline/surfaces/surface30` | `#1e1f20`          | `#1e1f20` |
| `baseline/surfaces/surface40` | `#282a2c`          | `#282a2c` |
| `baseline/surfaces/surface50` | `#333537`          | `#333537` |
| `baseline/surfaces/surface60` | `#37393b`          | `#37393b` |
| `baseline/surfaces/surface70` | `#dde3ea`          | `#dde3ea` |
| `baseline/surfaces/surface80` | `#e9eef6`          | `#e9eef6` |
| `baseline/surfaces/surface90` | `#f0f4f9`          | `#f0f4f9` |
| `baseline/surfaces/surface95` | `#f8fafd`          | `#f8fafd` |

### baseline/tab_strip_themes

| Variable Name                                     | Value / Definition | Preview   |
| :------------------------------------------------ | :----------------- | :-------- |
| `baseline/tab_strip_themes/tab_strip_blue/p10`    | `#00164d`          | `#00164d` |
| `baseline/tab_strip_themes/tab_strip_blue/p20`    | `#00297b`          | `#00297b` |
| `baseline/tab_strip_themes/tab_strip_blue/p25`    | `#003293`          | `#003293` |
| `baseline/tab_strip_themes/tab_strip_blue/p42`    | `#325ccd`          | `#325ccd` |
| `baseline/tab_strip_themes/tab_strip_blue/p80`    | `#b5c4ff`          | `#b5c4ff` |
| `baseline/tab_strip_themes/tab_strip_blue/p85`    | `#c8d3ff`          | `#c8d3ff` |
| `baseline/tab_strip_themes/tab_strip_blue/p90`    | `#dbe1ff`          | `#dbe1ff` |
| `baseline/tab_strip_themes/tab_strip_blue/p95`    | `#eff0ff`          | `#eff0ff` |
| `baseline/tab_strip_themes/tab_strip_cyan/p10`    | `#002022`          | `#002022` |
| `baseline/tab_strip_themes/tab_strip_cyan/p20`    | `#00363a`          | `#00363a` |
| `baseline/tab_strip_themes/tab_strip_cyan/p25`    | `#004347`          | `#004347` |
| `baseline/tab_strip_themes/tab_strip_cyan/p47`    | `#057c84`          | `#057c84` |
| `baseline/tab_strip_themes/tab_strip_cyan/p80`    | `#7ad4dd`          | `#7ad4dd` |
| `baseline/tab_strip_themes/tab_strip_cyan/p85`    | `#88e3eb`          | `#88e3eb` |
| `baseline/tab_strip_themes/tab_strip_cyan/p90`    | `#97f1fa`          | `#97f1fa` |
| `baseline/tab_strip_themes/tab_strip_cyan/p95`    | `#c7faff`          | `#c7faff` |
| `baseline/tab_strip_themes/tab_strip_green/p10`   | `#002108`          | `#002108` |
| `baseline/tab_strip_themes/tab_strip_green/p20`   | `#003914`          | `#003914` |
| `baseline/tab_strip_themes/tab_strip_green/p25`   | `#004619`          | `#004619` |
| `baseline/tab_strip_themes/tab_strip_green/p44`   | `#1a7736`          | `#1a7736` |
| `baseline/tab_strip_themes/tab_strip_green/p80`   | `#81da8d`          | `#81da8d` |
| `baseline/tab_strip_themes/tab_strip_green/p85`   | `#8fe89a`          | `#8fe89a` |
| `baseline/tab_strip_themes/tab_strip_green/p90`   | `#9cf7a7`          | `#9cf7a7` |
| `baseline/tab_strip_themes/tab_strip_green/p95`   | `#c6ffc7`          | `#c6ffc7` |
| `baseline/tab_strip_themes/tab_strip_grey/p10`    | `#171c22`          | `#171c22` |
| `baseline/tab_strip_themes/tab_strip_grey/p20`    | `#2c3137`          | `#2c3137` |
| `baseline/tab_strip_themes/tab_strip_grey/p25`    | `#373c42`          | `#373c42` |
| `baseline/tab_strip_themes/tab_strip_grey/p40`    | `#5a5f66`          | `#5a5f66` |
| `baseline/tab_strip_themes/tab_strip_grey/p80`    | `#c3c7cf`          | `#c3c7cf` |
| `baseline/tab_strip_themes/tab_strip_grey/p85`    | `#d0d5dd`          | `#d0d5dd` |
| `baseline/tab_strip_themes/tab_strip_grey/p90`    | `#edf1f9`          | `#edf1f9` |
| `baseline/tab_strip_themes/tab_strip_grey/p95`    | `#edf1f9`          | `#edf1f9` |
| `baseline/tab_strip_themes/tab_strip_lime/p10`    | `#181e00`          | `#181e00` |
| `baseline/tab_strip_themes/tab_strip_lime/p20`    | `#3b3400`          | `#3b3400` |
| `baseline/tab_strip_themes/tab_strip_lime/p25`    | `#354000`          | `#354000` |
| `baseline/tab_strip_themes/tab_strip_lime/p46`    | `#637505`          | `#637505` |
| `baseline/tab_strip_themes/tab_strip_lime/p80`    | `#bbd05f`          | `#bbd05f` |
| `baseline/tab_strip_themes/tab_strip_lime/p85`    | `#c9df6b`          | `#c9df6b` |
| `baseline/tab_strip_themes/tab_strip_lime/p90`    | `#d7ed78`          | `#d7ed78` |
| `baseline/tab_strip_themes/tab_strip_lime/p95`    | `#e5fb84`          | `#e5fb84` |
| `baseline/tab_strip_themes/tab_strip_magenta/p10` | `#3b0030`          | `#3b0030` |
| `baseline/tab_strip_themes/tab_strip_magenta/p20` | `#5f005e`          | `#5f005e` |
| `baseline/tab_strip_themes/tab_strip_magenta/p25` | `#72005f`          | `#72005f` |
| `baseline/tab_strip_themes/tab_strip_magenta/p47` | `#cc06ab`          | `#cc06ab` |
| `baseline/tab_strip_themes/tab_strip_magenta/p80` | `#ffade2`          | `#ffade2` |
| `baseline/tab_strip_themes/tab_strip_magenta/p85` | `#ffc3e8`          | `#ffc3e8` |
| `baseline/tab_strip_themes/tab_strip_magenta/p90` | `#ffd8ee`          | `#ffd8ee` |
| `baseline/tab_strip_themes/tab_strip_magenta/p95` | `#ffecf4`          | `#ffecf4` |
| `baseline/tab_strip_themes/tab_strip_orange/p10`  | `#271900`          | `#271900` |
| `baseline/tab_strip_themes/tab_strip_orange/p20`  | `#412d00`          | `#412d00` |
| `baseline/tab_strip_themes/tab_strip_orange/p25`  | `#4f3700`          | `#4f3700` |
| `baseline/tab_strip_themes/tab_strip_orange/p50`  | `#cc4e00`          | `#cc4e00` |
| `baseline/tab_strip_themes/tab_strip_orange/p80`  | `#f9bc41`          | `#f9bc41` |
| `baseline/tab_strip_themes/tab_strip_orange/p85`  | `#ffcd71`          | `#ffcd71` |
| `baseline/tab_strip_themes/tab_strip_orange/p90`  | `#ffdea7`          | `#ffdea7` |
| `baseline/tab_strip_themes/tab_strip_orange/p95`  | `#ffeed8`          | `#ffeed8` |
| `baseline/tab_strip_themes/tab_strip_purple/p10`  | `#270057`          | `#270057` |
| `baseline/tab_strip_themes/tab_strip_purple/p20`  | `#42008a`          | `#42008a` |
| `baseline/tab_strip_themes/tab_strip_purple/p25`  | `#5000a5`          | `#5000a5` |
| `baseline/tab_strip_themes/tab_strip_purple/p42`  | `#7c31e6`          | `#7c31e6` |
| `baseline/tab_strip_themes/tab_strip_purple/p80`  | `#d5bbff`          | `#d5bbff` |
| `baseline/tab_strip_themes/tab_strip_purple/p85`  | `#e0cbff`          | `#e0cbff` |
| `baseline/tab_strip_themes/tab_strip_purple/p90`  | `#ecdcff`          | `#ecdcff` |
| `baseline/tab_strip_themes/tab_strip_purple/p95`  | `#f7edff`          | `#f7edff` |
| `baseline/tab_strip_themes/tab_strip_red/p10`     | `#410002`          | `#410002` |
| `baseline/tab_strip_themes/tab_strip_red/p20`     | `#690005`          | `#690005` |
| `baseline/tab_strip_themes/tab_strip_red/p25`     | `#7e0008`          | `#7e0008` |
| `baseline/tab_strip_themes/tab_strip_red/p44`     | `#df000c`          | `#df000c` |
| `baseline/tab_strip_themes/tab_strip_red/p80`     | `#ffb4ab`          | `#ffb4ab` |
| `baseline/tab_strip_themes/tab_strip_red/p85`     | `#ffc7c1`          | `#ffc7c1` |
| `baseline/tab_strip_themes/tab_strip_red/p90`     | `#ffdad6`          | `#ffdad6` |
| `baseline/tab_strip_themes/tab_strip_red/p95`     | `#ffedea`          | `#ffedea` |

### baseline/tertiary

| Variable Name                  | Value / Definition | Preview   |
| :----------------------------- | :----------------- | :-------- |
| `baseline/tertiary/tertiary20` | `#0a3818`          | `#0a3818` |
| `baseline/tertiary/tertiary40` | `#146c2e`          | `#146c2e` |
| `baseline/tertiary/tertiary50` | `#00ac19`          | `#00ac19` |
| `baseline/tertiary/tertiary80` | `#6dd58c`          | `#6dd58c` |
| `baseline/tertiary/tertiary90` | `#c4eed0`          | `#c4eed0` |

______________________________________________________________________

## 2. Clank Typography

Variables from the `System styles` collection (`clank/font/*`).

### clank/font/font_family

| Variable Name                        | Value / Definition | Preview |
| :----------------------------------- | :----------------- | :------ |
| `clank/font/font_family/alternative` | `Google Sans Text` | —       |
| `clank/font/font_family/default`     | `Google Sans`      | —       |

### clank/font/font_size

| Variable Name                     | Value / Definition | Preview |
| :-------------------------------- | :----------------- | :------ |
| `clank/font/font_size/buttonText` | `14`               | —       |
| `clank/font/font_size/headline`   | `22`               | —       |
| `clank/font/font_size/headline2`  | `18`               | —       |
| `clank/font/font_size/headline3`  | `20`               | —       |
| `clank/font/font_size/textLarge`  | `16`               | —       |
| `clank/font/font_size/textMedium` | `14`               | —       |
| `clank/font/font_size/textSmall`  | `12`               | —       |

### clank/font/font_weight

| Variable Name                    | Value / Definition | Preview |
| :------------------------------- | :----------------- | :------ |
| `clank/font/font_weight/bold`    | `Bold`             | —       |
| `clank/font/font_weight/medium`  | `Medium`           | —       |
| `clank/font/font_weight/regular` | `Regular`          | —       |

### clank/font/letter_spacing

| Variable Name                          | Value / Definition | Preview |
| :------------------------------------- | :----------------- | :------ |
| `clank/font/letter_spacing/buttonText` | `0`                | —       |
| `clank/font/letter_spacing/headline`   | `0`                | —       |
| `clank/font/letter_spacing/headline2`  | `0`                | —       |
| `clank/font/letter_spacing/headline3`  | `0`                | —       |
| `clank/font/letter_spacing/textLarge`  | `0`                | —       |
| `clank/font/letter_spacing/textMedium` | `0`                | —       |
| `clank/font/letter_spacing/textSmall`  | `0`                | —       |

### clank/font/line_height

| Variable Name                       | Value / Definition | Preview |
| :---------------------------------- | :----------------- | :------ |
| `clank/font/line_height/buttonText` | `20`               | —       |
| `clank/font/line_height/headline`   | `28`               | —       |
| `clank/font/line_height/headline2`  | `24`               | —       |
| `clank/font/line_height/headline3`  | `26`               | —       |
| `clank/font/line_height/textLarge`  | `24`               | —       |
| `clank/font/line_height/textMedium` | `20`               | —       |
| `clank/font/line_height/textSmall`  | `16`               | —       |

______________________________________________________________________

## 3. Shape

Variables from the `System styles` collection (`clank/shape/*`).

### clank/shape/corner_radius

| Variable Name                            | Value / Definition | Preview |
| :--------------------------------------- | :----------------- | :------ |
| `clank/shape/corner_radius/0`            | `0`                | —       |
| `clank/shape/corner_radius/2`            | `2`                | —       |
| `clank/shape/corner_radius/3`            | `3`                | —       |
| `clank/shape/corner_radius/4`            | `4`                | —       |
| `clank/shape/corner_radius/6`            | `6`                | —       |
| `clank/shape/corner_radius/7`            | `7`                | —       |
| `clank/shape/corner_radius/8`            | `8`                | —       |
| `clank/shape/corner_radius/10`           | `10`               | —       |
| `clank/shape/corner_radius/12`           | `12`               | —       |
| `clank/shape/corner_radius/16`           | `16`               | —       |
| `clank/shape/corner_radius/20`           | `20`               | —       |
| `clank/shape/corner_radius/24`           | `24`               | —       |
| `clank/shape/corner_radius/32`           | `32`               | —       |
| `clank/shape/corner_radius/60`           | `60`               | —       |
| `clank/shape/corner_radius/80`           | `80`               | —       |
| `clank/shape/corner_radius/100`          | `100`              | —       |
| `clank/shape/corner_radius/fullyRounded` | `999`              | —       |

### clank/shape/spacing

| Variable Name            | Value / Definition | Preview |
| :----------------------- | :----------------- | :------ |
| `clank/shape/spacing/1`  | `1`                | —       |
| `clank/shape/spacing/2`  | `2`                | —       |
| `clank/shape/spacing/3`  | `3`                | —       |
| `clank/shape/spacing/4`  | `4`                | —       |
| `clank/shape/spacing/5`  | `5`                | —       |
| `clank/shape/spacing/6`  | `6`                | —       |
| `clank/shape/spacing/7`  | `7`                | —       |
| `clank/shape/spacing/8`  | `8`                | —       |
| `clank/shape/spacing/9`  | `9`                | —       |
| `clank/shape/spacing/10` | `10`               | —       |
| `clank/shape/spacing/12` | `12`               | —       |
| `clank/shape/spacing/14` | `14`               | —       |
| `clank/shape/spacing/15` | `15`               | —       |
| `clank/shape/spacing/16` | `16`               | —       |
| `clank/shape/spacing/18` | `18`               | —       |
| `clank/shape/spacing/20` | `20`               | —       |
| `clank/shape/spacing/24` | `24`               | —       |
| `clank/shape/spacing/26` | `26`               | —       |

______________________________________________________________________

## 4. Elevation

Variables from the `System styles` collection (`clank/elevation/*`), grouped by
surface.

### clank/elevation/bottom_sheets

| Variable Name                                  | Value / Definition | Preview     |
| :--------------------------------------------- | :----------------- | :---------- |
| `clank/elevation/bottom_sheets/ambient/blur`   | `3`                | —           |
| `clank/elevation/bottom_sheets/ambient/color`  | `#0000001f`        | `#0000001f` |
| `clank/elevation/bottom_sheets/ambient/spread` | `0`                | —           |
| `clank/elevation/bottom_sheets/ambient/x`      | `0`                | —           |
| `clank/elevation/bottom_sheets/ambient/y`      | `0`                | —           |
| `clank/elevation/bottom_sheets/key/blur`       | `13`               | —           |
| `clank/elevation/bottom_sheets/key/color`      | `#0000002b`        | `#0000002b` |
| `clank/elevation/bottom_sheets/key/spread`     | `0`                | —           |
| `clank/elevation/bottom_sheets/key/x`          | `0`                | —           |
| `clank/elevation/bottom_sheets/key/y`          | `0`                | —           |

### clank/elevation/messages_high

| Variable Name                                  | Value / Definition | Preview     |
| :--------------------------------------------- | :----------------- | :---------- |
| `clank/elevation/messages_high/ambient/blur`   | `6`                | —           |
| `clank/elevation/messages_high/ambient/color`  | `#3c404326`        | `#3c404326` |
| `clank/elevation/messages_high/ambient/spread` | `0`                | —           |
| `clank/elevation/messages_high/ambient/x`      | `0`                | —           |
| `clank/elevation/messages_high/ambient/y`      | `0`                | —           |
| `clank/elevation/messages_high/key/blur`       | `12`               | —           |
| `clank/elevation/messages_high/key/color`      | `#3c40431f`        | `#3c40431f` |
| `clank/elevation/messages_high/key/spread`     | `0`                | —           |
| `clank/elevation/messages_high/key/x`          | `0`                | —           |
| `clank/elevation/messages_high/key/y`          | `4`                | —           |

### clank/elevation/messages_low

| Variable Name                                 | Value / Definition | Preview     |
| :-------------------------------------------- | :----------------- | :---------- |
| `clank/elevation/messages_low/ambient/blur`   | `6`                | —           |
| `clank/elevation/messages_low/ambient/color`  | `#3c404326`        | `#3c404326` |
| `clank/elevation/messages_low/ambient/spread` | `0`                | —           |
| `clank/elevation/messages_low/ambient/x`      | `0`                | —           |
| `clank/elevation/messages_low/ambient/y`      | `0`                | —           |
| `clank/elevation/messages_low/key/blur`       | `2`                | —           |
| `clank/elevation/messages_low/key/color`      | `#3c40431f`        | `#3c40431f` |
| `clank/elevation/messages_low/key/spread`     | `0`                | —           |
| `clank/elevation/messages_low/key/x`          | `0`                | —           |
| `clank/elevation/messages_low/key/y`          | `0`                | —           |

### clank/elevation/toolbar

| Variable Name                            | Value / Definition | Preview     |
| :--------------------------------------- | :----------------- | :---------- |
| `clank/elevation/toolbar/ambient/blur`   | `3`                | —           |
| `clank/elevation/toolbar/ambient/color`  | `#00000033`        | `#00000033` |
| `clank/elevation/toolbar/ambient/spread` | `0`                | —           |
| `clank/elevation/toolbar/ambient/x`      | `0`                | —           |
| `clank/elevation/toolbar/ambient/y`      | `0`                | —           |
| `clank/elevation/toolbar/key/blur`       | `13`               | —           |
| `clank/elevation/toolbar/key/color`      | `#0000003d`        | `#0000003d` |
| `clank/elevation/toolbar/key/spread`     | `0`                | —           |
| `clank/elevation/toolbar/key/x`          | `0`                | —           |
| `clank/elevation/toolbar/key/y`          | `0`                | —           |

______________________________________________________________________

## 5. Styles

Composite Figma styles (`9` text styles and `5` effect styles) that build on the
variables above.

### Text Styles

| Variable Name           | Value / Definition               | Preview |
| :---------------------- | :------------------------------- | :------ |
| `buttonText`            | `Google Sans Medium 14/20`       | —       |
| `headline`              | `Google Sans Regular 22/28`      | —       |
| `headline2`             | `Google Sans Medium 18/24`       | —       |
| `ntpFeedOnly`           | `Google Sans Regular 20/26`      | —       |
| `textAccentMediumThick` | `Google Sans Medium 14/20`       | —       |
| `textLarge`             | `Google Sans Text Regular 16/24` | —       |
| `textMedium`            | `Google Sans Text Regular 14/20` | —       |
| `textMediumThick`       | `Google Sans Text Medium 14/20`  | —       |
| `textSmall`             | `Google Sans Text Regular 12/16` | —       |

### Effect Styles

| Variable Name          | Value / Definition                                        | Preview                                                   |
| :--------------------- | :-------------------------------------------------------- | :-------------------------------------------------------- |
| `Current/alWindow`     | `#46464a33 0px 24px 24px 0px; #46464a1a 0px 0px 24px 0px` | `#46464a33 0px 24px 24px 0px; #46464a1a 0px 0px 24px 0px` |
| `Current/bottomSheets` | `#0000001f 0px 0px 3px 0px; #0000002b 0px 0px 13px 0px`   | `#0000001f 0px 0px 3px 0px; #0000002b 0px 0px 13px 0px`   |
| `Current/menu`         | `#3c404326 0px 0px 6px 0px; #3c40431f 0px 0px 2px 0px`    | `#3c404326 0px 0px 6px 0px; #3c40431f 0px 0px 2px 0px`    |
| `Current/messages`     | `#3c404326 0px 0px 6px 0px; #3c40431f 0px 4px 12px 0px`   | `#3c404326 0px 0px 6px 0px; #3c40431f 0px 4px 12px 0px`   |
| `Current/toolbar`      | `#00000033 0px 0px 3px 0px; #0000003d 0px 0px 13px 0px`   | `#00000033 0px 0px 3px 0px; #0000003d 0px 0px 13px 0px`   |
