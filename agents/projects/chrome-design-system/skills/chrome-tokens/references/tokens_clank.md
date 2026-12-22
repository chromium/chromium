# Chrome Design System Token Mappings — Clank (Figma to Android)

This document maps all 402 Clank Figma design tokens cataloged in
[figma-variables-clank.md](./figma-variables-clank.md) to their equivalent
Android resource attributes, macros, colors, dimensions, styles, and Java
resolvers in Chromium.

- **Light Value** and **Dark Value** are the `Light` and `Dark` modes of the
  Figma `Baseline` collection (and `purple-light` / `purple-dark` default modes
  of `Tab groups`), with aliases and opacity modifiers resolved. A dash (`—`)
  means the token has no color modes in Figma.
- The `Tab groups` collection defines 9 color themes (`purple`, `magenta`,
  `red`, `orange`, `lime`, `green`, `cyan`, `blue`, `grey`) × `light`/`dark` (18
  modes total); individual per-color pairs are also listed under
  `clank/macro/tab_groups`.
- Do not use Figma variables prefixed with `❌` in new UI.
- **(none)** means no equivalent identifier was found in Chromium.

## Table of Contents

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
- [Token Resolution Pipelines](#token-resolution-pipelines)

______________________________________________________________________

## 1. Colors

Variables from the `Baseline` (`151`), `Static colors` (`15`), `Tab groups`
(`5`), and baseline `Reference colors` (`116`) collections (`287` total). The
`Green Theme` and `Peony Theme` collections and `themed/{green,peony}/*`
reference variables are excluded to match Desktop's baseline-only scope.

### clank/sys/color

| Figma Variable Name                         | Light Value | Dark Value | Clank (Android) Equivalent                                                                                                                               |
| :------------------------------------------ | :---------- | :--------- | :------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `clank/sys/color/error`                     | `#b3261e`   | `#f2b8b5`  | `?attr/colorError`                                                                                                                                       |
| `clank/sys/color/onError, oe`               | `#ffffff`   | `#370906`  | `?attr/colorOnError`                                                                                                                                     |
| `clank/sys/color/onPrimary, op`             | `#ffffff`   | `#062e6f`  | `?attr/colorOnPrimary` / `@macro/default_text_color_on_accent1` / `SemanticColorUtils.getColorOnPrimary(context)`                                        |
| `clank/sys/color/onPrimaryContainer, opc`   | `#0842a0`   | `#d3e3fd`  | `?attr/colorOnPrimaryContainer` / `@macro/default_text_color_on_accent1_container` / `SemanticColorUtils.getDefaultIconColorOnAccent1Container(context)` |
| `clank/sys/color/onSecondaryContainer, osc` | `#004a77`   | `#c2e7ff`  | `?attr/colorOnSecondaryContainer` / `@macro/default_text_color_on_accent2_container` / `SemanticColorUtils.getColorOnSecondaryContainer(context)`        |
| `clank/sys/color/onSurface, os`             | `#1f1f1f`   | `#e3e3e3`  | `?attr/colorOnSurface` / `@macro/default_text_color` / `SemanticColorUtils.getDefaultTextColor(context)`                                                 |
| `clank/sys/color/onSurfaceInverse, osi`     | `#f2f2f2`   | `#303030`  | `?attr/colorOnSurfaceInverse` / `@macro/default_icon_color_inverse` / `SemanticColorUtils.getColorOnSurfaceInverse(context)`                             |
| `clank/sys/color/onSurfaceVariant, osv`     | `#444746`   | `#c4c7c5`  | `?attr/colorOnSurfaceVariant` / `@macro/default_text_color_secondary` / `SemanticColorUtils.getDefaultTextColorSecondary(context)`                       |
| `clank/sys/color/outline`                   | `#747775`   | `#8e918f`  | `?attr/colorOutline` / `@macro/hairline_stroke_color` / `SemanticColorUtils.getColorOutline(context)`                                                    |
| `clank/sys/color/outlineVariant, ov`        | `#c4c7c5`   | `#444746`  | `?attr/colorOutlineVariant` / `SemanticColorUtils.getColorOutlineVariant(context)`                                                                       |
| `clank/sys/color/primary`                   | `#0b57d0`   | `#a8c7fa`  | `?attr/colorPrimary` / `@macro/default_control_color_active` / `SemanticColorUtils.getColorPrimary(context)`                                             |
| `clank/sys/color/primaryContainer, pc`      | `#d3e3fd`   | `#0842a0`  | `?attr/colorPrimaryContainer` / `SemanticColorUtils.getColorPrimaryContainer(context)`                                                                   |
| `clank/sys/color/sBright, sb`               | `#ffffff`   | `#37393b`  | `?attr/colorSurfaceBright` / `@macro/menu_bg_color` / `SemanticColorUtils.getColorSurfaceBright(context)`                                                |
| `clank/sys/color/sContainer, sc`            | `#f0f4f9`   | `#1e1f20`  | `?attr/colorSurfaceContainer` / `@macro/default_card_bg_color` / `SemanticColorUtils.getColorSurfaceContainer(context)`                                  |
| `clank/sys/color/sContainerHigh, sch`       | `#e9eef6`   | `#282a2c`  | `?attr/colorSurfaceContainerHigh` / `@macro/settings_bg_color` / `SemanticColorUtils.getColorSurfaceContainerHigh(context)`                              |
| `clank/sys/color/sContainerHighest, schh`   | `#dde3ea`   | `#333537`  | `?attr/colorSurfaceContainerHighest` / `SemanticColorUtils.getColorSurfaceContainerHighest(context)`                                                     |
| `clank/sys/color/sContainerLow, scl`        | `#f8fafd`   | `#1b1b1b`  | `?attr/colorSurfaceContainerLow` / `SemanticColorUtils.getColorSurfaceContainerLow(context)`                                                             |
| `clank/sys/color/sInverse, si`              | `#303030`   | `#e3e3e3`  | `?attr/colorSurfaceInverse` / `SemanticColorUtils.getColorSurfaceInverse(context)`                                                                       |
| `clank/sys/color/secondaryContainer, sc`    | `#c2e7ff`   | `#004a77`  | `?attr/colorSecondaryContainer` / `@macro/chip_bg_selected_color` / `SemanticColorUtils.getColorSecondaryContainer(context)`                             |
| `clank/sys/color/surface`                   | `#ffffff`   | `#131314`  | `?attr/colorSurface` / `@macro/default_bg_color` / `SemanticColorUtils.getColorSurface(context)`                                                         |

### clank/sys/state_layer

| Figma Variable Name                              | Light Value | Dark Value  | Clank (Android) Equivalent                                                           |
| :----------------------------------------------- | :---------- | :---------- | :----------------------------------------------------------------------------------- |
| `clank/sys/state_layer/onPrimary_12%`            | `#ffffff1f` | `#062e6f1f` | `@color/filled_button_ripple_color`                                                  |
| `clank/sys/state_layer/onPrimary_8%`             | `#ffffff14` | `#062e6f14` | `@color/filled_button_ripple_color`                                                  |
| `clank/sys/state_layer/onSecondaryContainer_10%` | `#004a771a` | `#c2e7ff1a` | `@macro/chip_state_layer_selected_color`                                             |
| `clank/sys/state_layer/onSecondaryContainer_8%`  | `#004a7714` | `#c2e7ff14` | `@macro/chip_state_layer_selected_color`                                             |
| `clank/sys/state_layer/onSurface_10%`            | `#1f1f1f1a` | `#e3e3e314` | `@dimen/filled_button_bg_disabled_alpha` (`0.12` in code)                            |
| `clank/sys/state_layer/onSurface_12%`            | `#1f1f1f1f` | `#e3e3e31f` | `@dimen/filled_button_bg_disabled_alpha` (`0.12`)                                    |
| `clank/sys/state_layer/onSurface_16%`            | `#1f1f1f29` | `#e3e3e329` | **(none)**                                                                           |
| `clank/sys/state_layer/onSurface_20%`            | `#1f1f1f33` | `#e3e3e333` | **(none)**                                                                           |
| `clank/sys/state_layer/onSurface_24%`            | `#1f1f1f3d` | `#e3e3e33d` | **(none)**                                                                           |
| `clank/sys/state_layer/onSurface_38%`            | `#1f1f1f61` | `#e3e3e361` | `@dimen/default_disabled_alpha` (`0.38`) / `@color/default_text_color_disabled_list` |
| `clank/sys/state_layer/onSurface_8%`             | `#1f1f1f14` | `#e3e3e314` | `@color/control_highlight_color`                                                     |
| `clank/sys/state_layer/primary_0%`               | `#0b57d000` | `#a8c7fa00` | **(none)**                                                                           |
| `clank/sys/state_layer/primary_10%`              | `#0b57d01a` | `#a8c7fa1a` | `?attr/globalTextButtonRippleColor` / `@color/text_button_ripple_color_list`         |
| `clank/sys/state_layer/primary_12%`              | `#0b57d01f` | `#a8c7fa1f` | `?attr/globalTextButtonRippleColor`                                                  |
| `clank/sys/state_layer/primary_15%`              | `#0b57d026` | `#a8c7fa26` | **(none)**                                                                           |
| `clank/sys/state_layer/primary_20%`              | `#0b57d033` | `#a8c7fa33` | **(none)**                                                                           |
| `clank/sys/state_layer/primary_30%`              | `#0b57d04d` | `#a8c7fa4d` | **(none)**                                                                           |
| `clank/sys/state_layer/primary_4%`               | `#0b57d00a` | `#a8c7fa0a` | `@dimen/default_hovered_alpha` (`0.04`)                                              |
| `clank/sys/state_layer/primary_8%`               | `#0b57d014` | `#a8c7fa14` | `?attr/globalTextButtonRippleColor` / `@color/text_button_ripple_color_list`         |
| `clank/sys/state_layer/sContainerHighest_0%`     | `#e9eef600` | `#282a2c00` | **(none)**                                                                           |
| `clank/sys/state_layer/sContainerHighest_10%`    | `#e9eef61a` | `#282a2c1a` | **(none)**                                                                           |
| `clank/sys/state_layer/❌ sBright_0%`            | `#ffffff00` | `#33353700` | **(none)**                                                                           |
| `clank/sys/state_layer/❌ surface_0%`            | `#ffffff00` | `#13131400` | **(none)**                                                                           |
| `clank/sys/state_layer/❌ surface_10%`           | `#ffffff1a` | `#062e6f1a` | `@color/filled_button_ripple_color`                                                  |
| `clank/sys/state_layer/❌ surface_15%`           | `#ffffff26` | `#062e6f26` | **(none)**                                                                           |
| `clank/sys/state_layer/❌ surface_20%`           | `#ffffff33` | `#ffffff33` | **(none)**                                                                           |
| `clank/sys/state_layer/❌ surface_8%`            | `#ffffff14` | `#062e6f14` | `@color/filled_button_ripple_color`                                                  |

### theme

| Figma Variable Name | Light Value | Dark Value | Clank (Android) Equivalent |
| :------------------ | :---------- | :--------- | :------------------------- |
| `theme`             | `light`     | `dark`     | **(none)**                 |

### clank/macro/bottom_sheets

| Figma Variable Name                                            | Light Value | Dark Value  | Clank (Android) Equivalent                                                     |
| :------------------------------------------------------------- | :---------- | :---------- | :----------------------------------------------------------------------------- |
| `clank/macro/bottom_sheets/bottom_sheet_bg_color`              | `#ffffff`   | `#282a2c`   | `@color/bottom_sheet_bg_color` / `SemanticColorUtils.getSheetBgColor(context)` |
| `clank/macro/bottom_sheets/⚠️ bottom_sheet_effect_end_color`   | `#25272b2b` | `#25272b2b` | **(none)**                                                                     |
| `clank/macro/bottom_sheets/⚠️ bottom_sheet_effect_start_color` | `#25272b1f` | `#25272b1f` | **(none)**                                                                     |

### clank/macro/chips

| Figma Variable Name                         | Light Value | Dark Value  | Clank (Android) Equivalent                                   |
| :------------------------------------------ | :---------- | :---------- | :----------------------------------------------------------- |
| `clank/macro/chips/chips_dragged`           | `#44474629` | `#c4c7c529` | `@macro/chip_state_layer_color`                              |
| `clank/macro/chips/chips_focused`           | `#4447461f` | `#c4c7c53d` | `@macro/chip_state_layer_color` / `@color/chip_ripple_color` |
| `clank/macro/chips/chips_hovered`           | `#44474614` | `#c4c7c529` | `@macro/chip_state_layer_color` / `@color/chip_ripple_color` |
| `clank/macro/chips/chips_outline`           | `#747775cc` | `#8e918fcc` | `@macro/chip_outline_color` / `@color/chip_stroke_color`     |
| `clank/macro/chips/chips_outline_disabled`  | `#7477751f` | `#8e918f1f` | `@color/chip_stroke_color`                                   |
| `clank/macro/chips/chips_pressed`           | `#4447461f` | `#c4c7c533` | `@macro/chip_state_layer_color` / `@color/chip_ripple_color` |
| `clank/macro/chips/chips_selected_disabled` | `#1f1f1f1f` | `#e3e3e31f` | **(none)**                                                   |
| `clank/macro/chips/chips_selected_dragged`  | `#004a7729` | `#c2e7ff29` | `@macro/chip_state_layer_selected_color`                     |
| `clank/macro/chips/chips_selected_focused`  | `#004a771f` | `#c2e7ff1f` | `@macro/chip_state_layer_selected_color`                     |
| `clank/macro/chips/chips_selected_hovered`  | `#004a7714` | `#c2e7ff14` | `@macro/chip_state_layer_selected_color`                     |
| `clank/macro/chips/chips_selected_pressed`  | `#004a771f` | `#c2e7ff1f` | `@macro/chip_state_layer_selected_color`                     |

### clank/macro/contextual_page

| Figma Variable Name                                         | Light Value | Dark Value | Clank (Android) Equivalent |
| :---------------------------------------------------------- | :---------- | :--------- | :------------------------- |
| `clank/macro/contextual_page/contextual_page_content_color` | `#1f1f1f`   | `#e3e3e3`  | **(none)**                 |

### clank/macro/dialog

| Figma Variable Name                            | Light Value | Dark Value | Clank (Android) Equivalent                                                |
| :--------------------------------------------- | :---------- | :--------- | :------------------------------------------------------------------------ |
| `clank/macro/dialog/dialog_bg_color`           | `#ffffff`   | `#282a2c`  | `@color/dialog_bg_color` / `SemanticColorUtils.getDialogBgColor(context)` |
| `clank/macro/dialog/tab_group_dialog_bg_color` | `#ffffff`   | `#1e1f20`  | `@color/tab_group_dialog_bg_color`                                        |

### clank/macro/dialog_tablet

| Figma Variable Name                                | Light Value | Dark Value | Clank (Android) Equivalent                                                |
| :------------------------------------------------- | :---------- | :--------- | :------------------------------------------------------------------------ |
| `clank/macro/dialog_tablet/dialog_tablet_bg_color` | `#ffffff`   | `#282a2c`  | `@color/dialog_bg_color` / `SemanticColorUtils.getDialogBgColor(context)` |

### clank/macro/divider

| Figma Variable Name                 | Light Value | Dark Value | Clank (Android) Equivalent                                             |
| :---------------------------------- | :---------- | :--------- | :--------------------------------------------------------------------- |
| `clank/macro/divider/divider_color` | `#dde3ea`   | `#444746`  | `@color/divider_color` / `SemanticColorUtils.getDividerColor(context)` |

### clank/macro/drag_handlebar

| Figma Variable Name                            | Light Value | Dark Value | Clank (Android) Equivalent                                                    |
| :--------------------------------------------- | :---------- | :--------- | :---------------------------------------------------------------------------- |
| `clank/macro/drag_handlebar/drag_handle_color` | `#dde3ea`   | `#444746`  | `@macro/drag_handle_color` / `SemanticColorUtils.getDragHandleColor(context)` |

### clank/macro/error

| Figma Variable Name                   | Light Value | Dark Value | Clank (Android) Equivalent |
| :------------------------------------ | :---------- | :--------- | :------------------------- |
| `clank/macro/error/default_red_color` | `#b3261e`   | `#f2b8b5`  | `@color/default_red`       |

### clank/macro/feed

| Figma Variable Name                    | Light Value | Dark Value | Clank (Android) Equivalent |
| :------------------------------------- | :---------- | :--------- | :------------------------- |
| `clank/macro/feed/ntp_module_bg_color` | `#ffffff`   | `#1e1f20`  | **(none)**                 |

### clank/macro/google_logo

| Figma Variable Name                     | Light Value | Dark Value | Clank (Android) Equivalent  |
| :-------------------------------------- | :---------- | :--------- | :-------------------------- |
| `clank/macro/google_logo/google_blue`   | `#4285f4`   | `#ffffff`  | `@color/google_logo_blue`   |
| `clank/macro/google_logo/google_green`  | `#34a853`   | `#ffffff`  | `@color/google_logo_green`  |
| `clank/macro/google_logo/google_grey`   | `#5f6368`   | `#ffffff`  | **(none)**                  |
| `clank/macro/google_logo/google_red`    | `#ea4335`   | `#ffffff`  | `@color/google_logo_red`    |
| `clank/macro/google_logo/google_yellow` | `#fbbc04`   | `#ffffff`  | `@color/google_logo_yellow` |

### clank/macro/illo

| Figma Variable Name                  | Light Value | Dark Value | Clank (Android) Equivalent |
| :----------------------------------- | :---------- | :--------- | :------------------------- |
| `clank/macro/illo/illo_primary_high` | `#4c8df6`   | `#7cacf8`  | **(none)**                 |
| `clank/macro/illo/illo_primary_low`  | `#a8c7fa`   | `#0b57d0`  | **(none)**                 |
| `clank/macro/illo/illo_primary_max`  | `#0b57d0`   | `#a8c7fa`  | **(none)**                 |
| `clank/macro/illo/illo_primary_mid`  | `#7cacf8`   | `#1b6ef3`  | **(none)**                 |
| `clank/macro/illo/illo_primary_min`  | `#d3e3fd`   | `#0842a0`  | **(none)**                 |
| `clank/macro/illo/illo_tertiary_low` | `#6dd58c`   | `#146c2e`  | **(none)**                 |

### clank/macro/interstitials

| Figma Variable Name                                | Light Value | Dark Value | Clank (Android) Equivalent |
| :------------------------------------------------- | :---------- | :--------- | :------------------------- |
| `clank/macro/interstitials/interstitials_bg_color` | `#ffffff`   | `#1e1f20`  | **(none)**                 |

### clank/macro/iph

| Figma Variable Name                   | Light Value | Dark Value | Clank (Android) Equivalent   |
| :------------------------------------ | :---------- | :--------- | :--------------------------- |
| `clank/macro/iph/iph_highlight_color` | `#0b57d0`   | `#a8c7fa`  | `@color/iph_highlight_color` |

### clank/macro/keyboard_accessory

| Figma Variable Name                                                  | Light Value | Dark Value  | Clank (Android) Equivalent |
| :------------------------------------------------------------------- | :---------- | :---------- | :------------------------- |
| `clank/macro/keyboard_accessory/autofill_suggestion_outline`         | `#747775b3` | `#8e918fb3` | **(none)**                 |
| `clank/macro/keyboard_accessory/keyboard_accessory_fade_end_color`   | `#ffffff`   | `#131314`   | **(none)**                 |
| `clank/macro/keyboard_accessory/keyboard_accessory_fade_start_color` | `#ffffff`   | `#131314`   | **(none)**                 |

### clank/macro/list_items

| Figma Variable Name                                 | Light Value | Dark Value | Clank (Android) Equivalent          |
| :-------------------------------------------------- | :---------- | :--------- | :---------------------------------- |
| `clank/macro/list_items/search_suggestion_bg_color` | `#ffffff`   | `#1b1b1b`  | `@color/search_suggestion_bg_color` |

### clank/macro/main_surfaces

| Figma Variable Name                                      | Light Value | Dark Value | Clank (Android) Equivalent |
| :------------------------------------------------------- | :---------- | :--------- | :------------------------- |
| `clank/macro/main_surfaces/main_screen_variant_bg_color` | `#f0f4f9`   | `#282a2c`  | **(none)**                 |

### clank/macro/menu_icon_button

| Figma Variable Name                                      | Light Value | Dark Value | Clank (Android) Equivalent |
| :------------------------------------------------------- | :---------- | :--------- | :------------------------- |
| `clank/macro/menu_icon_button/menu_icon_button_bg_color` | `#f0f4f9`   | `#282a2c`  | **(none)**                 |

### clank/macro/messages

| Figma Variable Name                                  | Light Value | Dark Value  | Clank (Android) Equivalent |
| :--------------------------------------------------- | :---------- | :---------- | :------------------------- |
| `clank/macro/messages/messages_bg_color`             | `#ffffff`   | `#282a2c`   | `@color/dialog_bg_color`   |
| `clank/macro/messages/⚠️ messages_icon_button_state` | `#3c40431a` | `#ffffff1a` | **(none)**                 |

### clank/macro/ntp_start

| Figma Variable Name                                     | Light Value | Dark Value | Clank (Android) Equivalent |
| :------------------------------------------------------ | :---------- | :--------- | :------------------------- |
| `clank/macro/ntp_start/feed_header_bg_color`            | `#f0f4f9`   | `#282a2c`  | **(none)**                 |
| `clank/macro/ntp_start/feed_header_selected_bg_color`   | `#0b57d026` | `#333537`  | **(none)**                 |
| `clank/macro/ntp_start/mvt_bg_color`                    | `#f0f4f9`   | `#282a2c`  | **(none)**                 |
| `clank/macro/ntp_start/ntp_bg_color`                    | `#e9eef6`   | `#131314`  | **(none)**                 |
| `clank/macro/ntp_start/ntp_fakebox_bg_color`            | `#e9eef6`   | `#1e1f20`  | **(none)**                 |
| `clank/macro/ntp_start/ntp_module_bg_color`             | `#ffffff`   | `#1e1f20`  | **(none)**                 |
| `clank/macro/ntp_start/ntp_module_placeholder_bg_color` | `#f0f4f9`   | `#282a2c`  | **(none)**                 |
| `clank/macro/ntp_start/price_indicator_text_grey_color` | `#444746`   | `#c4c7c5`  | **(none)**                 |

### clank/macro/omnibox

| Figma Variable Name                            | Light Value | Dark Value | Clank (Android) Equivalent              |
| :--------------------------------------------- | :---------- | :--------- | :-------------------------------------- |
| `clank/macro/omnibox/omnibox_bg_color`         | `#e9eef6`   | `#333537`  | `@color/toolbar_text_box_bg_color`      |
| `clank/macro/omnibox/omnibox_focused_bg_color` | `#ffffff`   | `#1b1b1b`  | `@color/omnibox_suggestion_dropdown_bg` |

### clank/macro/price_indicator

| Figma Variable Name                                    | Light Value | Dark Value | Clank (Android) Equivalent        |
| :----------------------------------------------------- | :---------- | :--------- | :-------------------------------- |
| `clank/macro/price_indicator/price_indicator_bg_color` | `#c4eed0`   | `#0a3818`  | `@color/price_indicator_bg_color` |

### clank/macro/search

| Figma Variable Name                  | Light Value | Dark Value | Clank (Android) Equivalent |
| :----------------------------------- | :---------- | :--------- | :------------------------- |
| `clank/macro/search/search_bg_color` | `#f0f4f9`   | `#282a2c`  | **(none)**                 |

### clank/macro/success

| Figma Variable Name                       | Light Value | Dark Value | Clank (Android) Equivalent |
| :---------------------------------------- | :---------- | :--------- | :------------------------- |
| `clank/macro/success/default_green_color` | `#146c2e`   | `#6dd58c`  | `@color/default_green`     |

### clank/macro/tab_groups

| Figma Variable Name                                      | Light Value | Dark Value | Clank (Android) Equivalent                                |
| :------------------------------------------------------- | :---------- | :--------- | :-------------------------------------------------------- |
| `clank/macro/tab_groups/blue/gtsContainerBg`             | `#c8d3ff`   | `#003293`  | `@color/tab_group_card_color_blue_refresh`                |
| `clank/macro/tab_groups/blue/gtsPlaceholderContainer`    | `#dbe1ff`   | `#00297b`  | `@color/tab_group_card_placeholder_color_blue_refresh`    |
| `clank/macro/tab_groups/blue/tabStrip`                   | `#325ccd`   | `#b5c4ff`  | `@color/tab_group_color_picker_blue_refresh`              |
| `clank/macro/tab_groups/blue/tabStripText`               | `#eff0ff`   | `#00164d`  | `@color/tab_group_color_picker_text_color_blue_refresh`   |
| `clank/macro/tab_groups/cyan/gtsContainerBg`             | `#88e3eb`   | `#004347`  | `@color/tab_group_card_color_cyan_refresh`                |
| `clank/macro/tab_groups/cyan/gtsPlaceholderContainer`    | `#97f1fa`   | `#00363a`  | `@color/tab_group_card_placeholder_color_cyan_refresh`    |
| `clank/macro/tab_groups/cyan/tabStrip`                   | `#057c84`   | `#7ad4dd`  | `@color/tab_group_color_picker_cyan_refresh`              |
| `clank/macro/tab_groups/cyan/tabStripText`               | `#c7faff`   | `#002022`  | `@color/tab_group_color_picker_text_color_cyan_refresh`   |
| `clank/macro/tab_groups/green/gtsContainerBg`            | `#8fe89a`   | `#004619`  | `@color/tab_group_card_color_green_refresh`               |
| `clank/macro/tab_groups/green/gtsPlaceholderContainer`   | `#9cf7a7`   | `#003914`  | `@color/tab_group_card_placeholder_color_green_refresh`   |
| `clank/macro/tab_groups/green/tabStrip`                  | `#1a7736`   | `#81da8d`  | `@color/tab_group_color_picker_green_refresh`             |
| `clank/macro/tab_groups/green/tabStripText`              | `#c6ffc7`   | `#002108`  | `@color/tab_group_color_picker_text_color_green_refresh`  |
| `clank/macro/tab_groups/grey/gtsContainerBg`             | `#d0d5dd`   | `#373c42`  | `@color/tab_group_card_color_grey_refresh`                |
| `clank/macro/tab_groups/grey/gtsPlaceholderContainer`    | `#edf1f9`   | `#2c3137`  | `@color/tab_group_card_placeholder_color_grey_refresh`    |
| `clank/macro/tab_groups/grey/tabStrip`                   | `#5a5f66`   | `#c3c7cf`  | `@color/tab_group_color_picker_grey_refresh`              |
| `clank/macro/tab_groups/grey/tabStripText`               | `#edf1f9`   | `#171c22`  | `@color/tab_group_color_picker_text_color_grey_refresh`   |
| `clank/macro/tab_groups/lime/gtsContainerBg`             | `#c9df6b`   | `#354000`  | `@color/tab_group_card_color_yellow_refresh`              |
| `clank/macro/tab_groups/lime/gtsPlaceholderContainer`    | `#d7ed78`   | `#3b3400`  | `@color/tab_group_card_placeholder_color_yellow_refresh`  |
| `clank/macro/tab_groups/lime/tabStrip`                   | `#637505`   | `#bbd05f`  | `@color/tab_group_color_picker_yellow_refresh`            |
| `clank/macro/tab_groups/lime/tabStripText`               | `#e5fb84`   | `#181e00`  | `@color/tab_group_color_picker_text_color_yellow_refresh` |
| `clank/macro/tab_groups/magenta/gtsContainerBg`          | `#ffc3e8`   | `#72005f`  | `@color/tab_group_card_color_pink_refresh`                |
| `clank/macro/tab_groups/magenta/gtsPlaceholderContainer` | `#ffd8ee`   | `#5f005e`  | `@color/tab_group_card_placeholder_color_pink_refresh`    |
| `clank/macro/tab_groups/magenta/tabStrip`                | `#cc06ab`   | `#ffade2`  | `@color/tab_group_color_picker_pink_refresh`              |
| `clank/macro/tab_groups/magenta/tabStripText`            | `#ffecf4`   | `#3b0030`  | `@color/tab_group_color_picker_text_color_pink_refresh`   |
| `clank/macro/tab_groups/orange/gtsContainerBg`           | `#ffcd71`   | `#4f3700`  | `@color/tab_group_card_color_orange_refresh`              |
| `clank/macro/tab_groups/orange/gtsPlaceholderContainer`  | `#ffdea7`   | `#412d00`  | `@color/tab_group_card_placeholder_color_orange_refresh`  |
| `clank/macro/tab_groups/orange/tabStrip`                 | `#cc4e00`   | `#f9bc41`  | `@color/tab_group_color_picker_orange_refresh`            |
| `clank/macro/tab_groups/orange/tabStripText`             | `#ffeed8`   | `#271900`  | `@color/tab_group_color_picker_text_color_orange_refresh` |
| `clank/macro/tab_groups/purple/gtsContainerBg`           | `#e0cbff`   | `#5000a5`  | `@color/tab_group_card_color_purple_refresh`              |
| `clank/macro/tab_groups/purple/gtsPlaceholderContainer`  | `#ecdcff`   | `#42008a`  | `@color/tab_group_card_placeholder_color_purple_refresh`  |
| `clank/macro/tab_groups/purple/tabStrip`                 | `#7c31e6`   | `#d5bbff`  | `@color/tab_group_color_picker_purple_refresh`            |
| `clank/macro/tab_groups/purple/tabStripText`             | `#f7edff`   | `#270057`  | `@color/tab_group_color_picker_text_color_purple_refresh` |
| `clank/macro/tab_groups/red/gtsContainerBg`              | `#ffc7c1`   | `#7e0008`  | `@color/tab_group_card_color_red_refresh`                 |
| `clank/macro/tab_groups/red/gtsPlaceholderContainer`     | `#ffdad6`   | `#690005`  | `@color/tab_group_card_placeholder_color_red_refresh`     |
| `clank/macro/tab_groups/red/tabStrip`                    | `#df000c`   | `#ffb4ab`  | `@color/tab_group_color_picker_red_refresh`               |
| `clank/macro/tab_groups/red/tabStripText`                | `#ffedea`   | `#410002`  | `@color/tab_group_color_picker_text_color_red_refresh`    |

### clank/macro/tab_strip_tablet

| Figma Variable Name                                                  | Light Value | Dark Value  | Clank (Android) Equivalent |
| :------------------------------------------------------------------- | :---------- | :---------- | :------------------------- |
| `clank/macro/tab_strip_tablet/tab_strip_divider_color`               | `#0b57d04d` | `#444746`   | **(none)**                 |
| `clank/macro/tab_strip_tablet/tab_strip_fade_end_color`              | `#dde3ea00` | `#33353700` | **(none)**                 |
| `clank/macro/tab_strip_tablet/tab_strip_fade_overscroll_end_color`   | `#dde3ea00` | `#33353700` | **(none)**                 |
| `clank/macro/tab_strip_tablet/tab_strip_fade_overscroll_start_color` | `#dde3ea`   | `#333537`   | **(none)**                 |
| `clank/macro/tab_strip_tablet/tab_strip_fade_start_color`            | `#dde3ea`   | `#333537`   | **(none)**                 |
| `clank/macro/tab_strip_tablet/tab_strip_selected_fade_end_color`     | `#ffffff`   | `#131314`   | **(none)**                 |
| `clank/macro/tab_strip_tablet/tab_strip_selected_fade_start_color`   | `#ffffff00` | `#13131400` | **(none)**                 |

### clank/macro/toolbar_mobile

| Figma Variable Name                                       | Light Value | Dark Value | Clank (Android) Equivalent |
| :-------------------------------------------------------- | :---------- | :--------- | :------------------------- |
| `clank/macro/toolbar_mobile/toolbar_focused_bg_color`     | `#f0f4f9`   | `#282a2c`  | **(none)**                 |
| `clank/macro/toolbar_mobile/toolbar_icon_bg_color`        | `#ffffff`   | `#f2b8b5`  | **(none)**                 |
| `clank/macro/toolbar_mobile/toolbar_malicious_bg_color`   | `#b3261e`   | `#131314`  | **(none)**                 |
| `clank/macro/toolbar_mobile/toolbar_malicious_icon_color` | `#ffffff`   | `#e3e3e3`  | **(none)**                 |

### clank/sys/static

| Figma Variable Name              | Light Value | Dark Value | Clank (Android) Equivalent                             |
| :------------------------------- | :---------- | :--------- | :----------------------------------------------------- |
| `clank/sys/static/black`         | `#000000`   | —          | `@android:color/black` / `@color/baseline_neutral_0`   |
| `clank/sys/static/error40`       | `#b3261e`   | —          | `@color/baseline_error_40`                             |
| `clank/sys/static/error80`       | `#f2b8b5`   | —          | `@color/baseline_error_80`                             |
| `clank/sys/static/googleBlue`    | `#4285f4`   | —          | `@color/google_logo_blue`                              |
| `clank/sys/static/googleGreen`   | `#34a853`   | —          | `@color/google_logo_green`                             |
| `clank/sys/static/googleRed`     | `#ea4335`   | —          | `@color/google_logo_red`                               |
| `clank/sys/static/googleYellow`  | `#fbbc04`   | —          | `@color/google_logo_yellow`                            |
| `clank/sys/static/primary40`     | `#0b57d0`   | —          | `@color/baseline_primary_40`                           |
| `clank/sys/static/scrim`         | `#000000a6` | —          | `@color/default_scrim_color`                           |
| `clank/sys/static/secondary90`   | `#c2e7ff`   | —          | `@color/baseline_secondary_90`                         |
| `clank/sys/static/shadow`        | `#000000`   | —          | `@android:color/black`                                 |
| `clank/sys/static/talkbackColor` | `#00ac19`   | —          | **(none)**                                             |
| `clank/sys/static/tertiary40`    | `#146c2e`   | —          | `@color/baseline_tertiary_40`                          |
| `clank/sys/static/tertiary80`    | `#6dd58c`   | —          | `@color/baseline_tertiary_80`                          |
| `clank/sys/static/white`         | `#ffffff`   | —          | `@android:color/white` / `@color/baseline_neutral_100` |

### Tab groups (default purple mode)

| Figma Variable Name       | Light Value | Dark Value | Clank (Android) Equivalent                                                               |
| :------------------------ | :---------- | :--------- | :--------------------------------------------------------------------------------------- |
| `tabStrip`                | `#7c31e6`   | `#d5bbff`  | **(none)** (varies by color mode; see [clank/macro/tab_groups](#clank_macro_tab_groups)) |
| `tabStripText`            | `#f7edff`   | `#270057`  | **(none)** (varies by color mode; see [clank/macro/tab_groups](#clank_macro_tab_groups)) |
| `gtsContainerBg`          | `#e0cbff`   | `#5000a5`  | **(none)** (varies by color mode; see [clank/macro/tab_groups](#clank_macro_tab_groups)) |
| `gtsPlaceholderContainer` | `#ecdcff`   | `#42008a`  | **(none)** (varies by color mode; see [clank/macro/tab_groups](#clank_macro_tab_groups)) |
| `gtsTabGroupText`         | `#270057`   | `#f7edff`  | **(none)** (varies by color mode; see [clank/macro/tab_groups](#clank_macro_tab_groups)) |

### baseline/error

| Figma Variable Name      | Light Value | Dark Value | Clank (Android) Equivalent |
| :----------------------- | :---------- | :--------- | :------------------------- |
| `baseline/error/error10` | `#370906`   | —          | **(none)**                 |
| `baseline/error/error40` | `#b3261e`   | —          | `@color/baseline_error_40` |
| `baseline/error/error80` | `#f2b8b5`   | —          | `@color/baseline_error_80` |

### baseline/google_brand_colors

| Figma Variable Name                   | Light Value | Dark Value | Clank (Android) Equivalent  |
| :------------------------------------ | :---------- | :--------- | :-------------------------- |
| `baseline/google_brand_colors/blue`   | `#4285f4`   | —          | `@color/google_logo_blue`   |
| `baseline/google_brand_colors/green`  | `#34a853`   | —          | `@color/google_logo_green`  |
| `baseline/google_brand_colors/grey`   | `#5f6368`   | —          | **(none)**                  |
| `baseline/google_brand_colors/red`    | `#ea4335`   | —          | `@color/google_logo_red`    |
| `baseline/google_brand_colors/yellow` | `#fbbc04`   | —          | `@color/google_logo_yellow` |

### baseline/neutral

| Figma Variable Name           | Light Value | Dark Value | Clank (Android) Equivalent    |
| :---------------------------- | :---------- | :--------- | :---------------------------- |
| `baseline/neutral/neutral0`   | `#000000`   | —          | `@color/baseline_neutral_0`   |
| `baseline/neutral/neutral10`  | `#1f1f1f`   | —          | `@color/baseline_neutral_10`  |
| `baseline/neutral/neutral100` | `#ffffff`   | —          | `@color/baseline_neutral_100` |
| `baseline/neutral/neutral20`  | `#303030`   | —          | `@color/baseline_neutral_20`  |
| `baseline/neutral/neutral90`  | `#e3e3e3`   | —          | `@color/baseline_neutral_90`  |
| `baseline/neutral/neutral95`  | `#f2f2f2`   | —          | `@color/baseline_neutral_95`  |

### baseline/neutral_variant

| Figma Variable Name                         | Light Value | Dark Value | Clank (Android) Equivalent           |
| :------------------------------------------ | :---------- | :--------- | :----------------------------------- |
| `baseline/neutral_variant/neutralVariant20` | `#25272b`   | —          | **(none)**                           |
| `baseline/neutral_variant/neutralVariant30` | `#444746`   | —          | `@color/baseline_neutral_variant_30` |
| `baseline/neutral_variant/neutralVariant50` | `#747775`   | —          | `@color/baseline_neutral_variant_50` |
| `baseline/neutral_variant/neutralVariant60` | `#8e918f`   | —          | `@color/baseline_neutral_variant_60` |
| `baseline/neutral_variant/neutralVariant80` | `#c4c7c5`   | —          | `@color/baseline_neutral_variant_80` |
| `baseline/neutral_variant/neutralVariant90` | `#e1e3e1`   | —          | `@color/baseline_neutral_variant_90` |

### baseline/primary

| Figma Variable Name          | Light Value | Dark Value | Clank (Android) Equivalent   |
| :--------------------------- | :---------- | :--------- | :--------------------------- |
| `baseline/primary/primary10` | `#041e49`   | —          | `@color/baseline_primary_10` |
| `baseline/primary/primary20` | `#062e6f`   | —          | `@color/baseline_primary_20` |
| `baseline/primary/primary30` | `#0842a0`   | —          | `@color/baseline_primary_30` |
| `baseline/primary/primary40` | `#0b57d0`   | —          | `@color/baseline_primary_40` |
| `baseline/primary/primary80` | `#a8c7fa`   | —          | `@color/baseline_primary_80` |
| `baseline/primary/primary90` | `#d3e3fd`   | —          | `@color/baseline_primary_90` |

### baseline/secondary

| Figma Variable Name              | Light Value | Dark Value | Clank (Android) Equivalent     |
| :------------------------------- | :---------- | :--------- | :----------------------------- |
| `baseline/secondary/secondary10` | `#001d35`   | —          | **(none)**                     |
| `baseline/secondary/secondary30` | `#004a77`   | —          | `@color/baseline_secondary_30` |
| `baseline/secondary/secondary90` | `#c2e7ff`   | —          | `@color/baseline_secondary_90` |

### baseline/surfaces

| Figma Variable Name           | Light Value | Dark Value | Clank (Android) Equivalent                            |
| :---------------------------- | :---------- | :--------- | :---------------------------------------------------- |
| `baseline/surfaces/surface10` | `#131314`   | —          | `@color/gm3_baseline_surface_dark`                    |
| `baseline/surfaces/surface20` | `#1b1b1b`   | —          | `@color/gm3_baseline_surface_container_low_dark`      |
| `baseline/surfaces/surface30` | `#1e1f20`   | —          | `@color/gm3_baseline_surface_container_dark`          |
| `baseline/surfaces/surface40` | `#282a2c`   | —          | `@color/gm3_baseline_surface_container_high_dark`     |
| `baseline/surfaces/surface50` | `#333537`   | —          | `@color/gm3_baseline_surface_container_highest_dark`  |
| `baseline/surfaces/surface60` | `#37393b`   | —          | `@color/gm3_baseline_surface_bright_dark`             |
| `baseline/surfaces/surface70` | `#dde3ea`   | —          | `@color/gm3_baseline_surface_container_highest_light` |
| `baseline/surfaces/surface80` | `#e9eef6`   | —          | `@color/gm3_baseline_surface_container_high_light`    |
| `baseline/surfaces/surface90` | `#f0f4f9`   | —          | `@color/gm3_baseline_surface_container_light`         |
| `baseline/surfaces/surface95` | `#f8fafd`   | —          | `@color/gm3_baseline_surface_container_low_light`     |

### baseline/tab_strip_themes

| Figma Variable Name                               | Light Value | Dark Value | Clank (Android) Equivalent |
| :------------------------------------------------ | :---------- | :--------- | :------------------------- |
| `baseline/tab_strip_themes/tab_strip_blue/p10`    | `#00164d`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_blue/p20`    | `#00297b`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_blue/p25`    | `#003293`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_blue/p42`    | `#325ccd`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_blue/p80`    | `#b5c4ff`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_blue/p85`    | `#c8d3ff`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_blue/p90`    | `#dbe1ff`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_blue/p95`    | `#eff0ff`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_cyan/p10`    | `#002022`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_cyan/p20`    | `#00363a`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_cyan/p25`    | `#004347`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_cyan/p47`    | `#057c84`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_cyan/p80`    | `#7ad4dd`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_cyan/p85`    | `#88e3eb`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_cyan/p90`    | `#97f1fa`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_cyan/p95`    | `#c7faff`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_green/p10`   | `#002108`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_green/p20`   | `#003914`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_green/p25`   | `#004619`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_green/p44`   | `#1a7736`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_green/p80`   | `#81da8d`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_green/p85`   | `#8fe89a`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_green/p90`   | `#9cf7a7`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_green/p95`   | `#c6ffc7`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_grey/p10`    | `#171c22`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_grey/p20`    | `#2c3137`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_grey/p25`    | `#373c42`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_grey/p40`    | `#5a5f66`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_grey/p80`    | `#c3c7cf`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_grey/p85`    | `#d0d5dd`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_grey/p90`    | `#edf1f9`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_grey/p95`    | `#edf1f9`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_lime/p10`    | `#181e00`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_lime/p20`    | `#3b3400`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_lime/p25`    | `#354000`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_lime/p46`    | `#637505`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_lime/p80`    | `#bbd05f`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_lime/p85`    | `#c9df6b`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_lime/p90`    | `#d7ed78`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_lime/p95`    | `#e5fb84`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_magenta/p10` | `#3b0030`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_magenta/p20` | `#5f005e`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_magenta/p25` | `#72005f`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_magenta/p47` | `#cc06ab`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_magenta/p80` | `#ffade2`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_magenta/p85` | `#ffc3e8`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_magenta/p90` | `#ffd8ee`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_magenta/p95` | `#ffecf4`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_orange/p10`  | `#271900`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_orange/p20`  | `#412d00`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_orange/p25`  | `#4f3700`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_orange/p50`  | `#cc4e00`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_orange/p80`  | `#f9bc41`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_orange/p85`  | `#ffcd71`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_orange/p90`  | `#ffdea7`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_orange/p95`  | `#ffeed8`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_purple/p10`  | `#270057`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_purple/p20`  | `#42008a`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_purple/p25`  | `#5000a5`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_purple/p42`  | `#7c31e6`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_purple/p80`  | `#d5bbff`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_purple/p85`  | `#e0cbff`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_purple/p90`  | `#ecdcff`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_purple/p95`  | `#f7edff`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_red/p10`     | `#410002`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_red/p20`     | `#690005`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_red/p25`     | `#7e0008`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_red/p44`     | `#df000c`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_red/p80`     | `#ffb4ab`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_red/p85`     | `#ffc7c1`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_red/p90`     | `#ffdad6`   | —          | **(none)**                 |
| `baseline/tab_strip_themes/tab_strip_red/p95`     | `#ffedea`   | —          | **(none)**                 |

### baseline/tertiary

| Figma Variable Name            | Light Value | Dark Value | Clank (Android) Equivalent    |
| :----------------------------- | :---------- | :--------- | :---------------------------- |
| `baseline/tertiary/tertiary20` | `#0a3818`   | —          | `@color/baseline_tertiary_20` |
| `baseline/tertiary/tertiary40` | `#146c2e`   | —          | `@color/baseline_tertiary_40` |
| `baseline/tertiary/tertiary50` | `#00ac19`   | —          | **(none)**                    |
| `baseline/tertiary/tertiary80` | `#6dd58c`   | —          | `@color/baseline_tertiary_80` |
| `baseline/tertiary/tertiary90` | `#c4eed0`   | —          | `@color/baseline_tertiary_90` |

______________________________________________________________________

## 2. Clank Typography

Variables from the `System styles` collection (`clank/font/*`).

### clank/font/font_family

| Figma Variable Name                  | Light Value        | Dark Value | Clank (Android) Equivalent         |
| :----------------------------------- | :----------------- | :--------- | :--------------------------------- |
| `clank/font/font_family/alternative` | `Google Sans Text` | —          | `sans-serif`                       |
| `clank/font/font_family/default`     | `Google Sans`      | —          | `@font/accent_font` / `sans-serif` |

### clank/font/font_size

| Figma Variable Name               | Light Value | Dark Value | Clank (Android) Equivalent             |
| :-------------------------------- | :---------- | :--------- | :------------------------------------- |
| `clank/font/font_size/buttonText` | `14`        | —          | `@dimen/text_size_medium` (`14sp`)     |
| `clank/font/font_size/headline`   | `22`        | —          | `@dimen/headline_size` (`22sp`)        |
| `clank/font/font_size/headline2`  | `18`        | —          | `@dimen/headline2_size` (`18sp`)       |
| `clank/font/font_size/headline3`  | `20`        | —          | `@dimen/headline_size_medium` (`20sp`) |
| `clank/font/font_size/textLarge`  | `16`        | —          | `@dimen/text_size_large` (`16sp`)      |
| `clank/font/font_size/textMedium` | `14`        | —          | `@dimen/text_size_medium` (`14sp`)     |
| `clank/font/font_size/textSmall`  | `12`        | —          | `@dimen/text_size_small` (`12sp`)      |

### clank/font/font_weight

| Figma Variable Name              | Light Value | Dark Value | Clank (Android) Equivalent                                |
| :------------------------------- | :---------- | :--------- | :-------------------------------------------------------- |
| `clank/font/font_weight/bold`    | `Bold`      | —          | `android:textStyle="bold"`                                |
| `clank/font/font_weight/medium`  | `Medium`    | —          | `sans-serif-medium` (`@style/TextAppearance.MediumStyle`) |
| `clank/font/font_weight/regular` | `Regular`   | —          | `android:textStyle="normal"`                              |

### clank/font/letter_spacing

| Figma Variable Name                    | Light Value | Dark Value | Clank (Android) Equivalent |
| :------------------------------------- | :---------- | :--------- | :------------------------- |
| `clank/font/letter_spacing/buttonText` | `0`         | —          | **(none)**                 |
| `clank/font/letter_spacing/headline`   | `0`         | —          | **(none)**                 |
| `clank/font/letter_spacing/headline2`  | `0`         | —          | **(none)**                 |
| `clank/font/letter_spacing/headline3`  | `0`         | —          | **(none)**                 |
| `clank/font/letter_spacing/textLarge`  | `0`         | —          | **(none)**                 |
| `clank/font/letter_spacing/textMedium` | `0`         | —          | **(none)**                 |
| `clank/font/letter_spacing/textSmall`  | `0`         | —          | **(none)**                 |

### clank/font/line_height

| Figma Variable Name                 | Light Value | Dark Value | Clank (Android) Equivalent                 |
| :---------------------------------- | :---------- | :--------- | :----------------------------------------- |
| `clank/font/line_height/buttonText` | `20`        | —          | `@dimen/text_size_medium_leading` (`20sp`) |
| `clank/font/line_height/headline`   | `28`        | —          | `@dimen/headline_size_leading` (`28sp`)    |
| `clank/font/line_height/headline2`  | `24`        | —          | `@dimen/headline2_size_leading` (`24sp`)   |
| `clank/font/line_height/headline3`  | `26`        | —          | **(none)**                                 |
| `clank/font/line_height/textLarge`  | `24`        | —          | `@dimen/text_size_large_leading` (`24sp`)  |
| `clank/font/line_height/textMedium` | `20`        | —          | `@dimen/text_size_medium_leading` (`20sp`) |
| `clank/font/line_height/textSmall`  | `16`        | —          | `@dimen/text_size_small_leading` (`16sp`)  |

______________________________________________________________________

## 3. Shape

Variables from the `System styles` collection (`clank/shape/*`).

### clank/shape/corner_radius

| Figma Variable Name                      | Light Value | Dark Value | Clank (Android) Equivalent                                                                   |
| :--------------------------------------- | :---------- | :--------- | :------------------------------------------------------------------------------------------- |
| `clank/shape/corner_radius/0`            | `0`         | —          | `0dp`                                                                                        |
| `clank/shape/corner_radius/2`            | `2`         | —          | `2dp`                                                                                        |
| `clank/shape/corner_radius/3`            | `3`         | —          | `3dp`                                                                                        |
| `clank/shape/corner_radius/4`            | `4`         | —          | `4dp` / `@dimen/default_favicon_corner_radius`                                               |
| `clank/shape/corner_radius/6`            | `6`         | —          | `6dp`                                                                                        |
| `clank/shape/corner_radius/7`            | `7`         | —          | `7dp`                                                                                        |
| `clank/shape/corner_radius/8`            | `8`         | —          | `8dp` / `@dimen/bookmark_bar_chip_corner_radius` / `@dimen/drag_shadow_border_corner_radius` |
| `clank/shape/corner_radius/10`           | `10`        | —          | `10dp`                                                                                       |
| `clank/shape/corner_radius/12`           | `12`        | —          | `12dp`                                                                                       |
| `clank/shape/corner_radius/16`           | `16`        | —          | `16dp` / `@dimen/popup_bg_corner_radius_16dp` / `@drawable/card_background_corners_16dp`     |
| `clank/shape/corner_radius/20`           | `20`        | —          | `20dp`                                                                                       |
| `clank/shape/corner_radius/24`           | `24`        | —          | `24dp`                                                                                       |
| `clank/shape/corner_radius/32`           | `32`        | —          | `32dp`                                                                                       |
| `clank/shape/corner_radius/60`           | `60`        | —          | `60dp`                                                                                       |
| `clank/shape/corner_radius/80`           | `80`        | —          | `80dp`                                                                                       |
| `clank/shape/corner_radius/100`          | `100`       | —          | `100dp` / `@dimen/button_compat_corner_radius`                                               |
| `clank/shape/corner_radius/fullyRounded` | `999`       | —          | `@dimen/button_compat_corner_radius` (`500dp` pill shape)                                    |

### clank/shape/spacing

| Figma Variable Name      | Light Value | Dark Value | Clank (Android) Equivalent                                                                                     |
| :----------------------- | :---------- | :--------- | :------------------------------------------------------------------------------------------------------------- |
| `clank/shape/spacing/1`  | `1`         | —          | `1dp`                                                                                                          |
| `clank/shape/spacing/2`  | `2`         | —          | `2dp`                                                                                                          |
| `clank/shape/spacing/3`  | `3`         | —          | `3dp`                                                                                                          |
| `clank/shape/spacing/4`  | `4`         | —          | `4dp` / `@dimen/button_bg_vertical_inset`                                                                      |
| `clank/shape/spacing/5`  | `5`         | —          | `5dp`                                                                                                          |
| `clank/shape/spacing/6`  | `6`         | —          | `6dp` / `@dimen/fusebox_popover_plus_button_start_margin`                                                      |
| `clank/shape/spacing/7`  | `7`         | —          | `7dp`                                                                                                          |
| `clank/shape/spacing/8`  | `8`         | —          | `8dp` / `@dimen/button_bar_stacked_margin`                                                                     |
| `clank/shape/spacing/9`  | `9`         | —          | `9dp`                                                                                                          |
| `clank/shape/spacing/10` | `10`        | —          | `10dp` / `@dimen/dropdown_item_label_margin`                                                                   |
| `clank/shape/spacing/12` | `12`        | —          | `12dp` / `@dimen/chrome_bullet_gap`                                                                            |
| `clank/shape/spacing/14` | `14`        | —          | `14dp`                                                                                                         |
| `clank/shape/spacing/15` | `15`        | —          | `15dp`                                                                                                         |
| `clank/shape/spacing/16` | `16`        | —          | `16dp` / `@dimen/modal_dialog_control_horizontal_padding_filled` / `@dimen/overflow_menu_item_lateral_padding` |
| `clank/shape/spacing/18` | `18`        | —          | `18dp`                                                                                                         |
| `clank/shape/spacing/20` | `20`        | —          | `20dp`                                                                                                         |
| `clank/shape/spacing/24` | `24`        | —          | `24dp` / `@dimen/ntp_search_box_top_margin_if_no_logo`                                                         |
| `clank/shape/spacing/26` | `26`        | —          | `26dp`                                                                                                         |

______________________________________________________________________

## 4. Elevation

Variables from the `System styles` collection (`clank/elevation/*`), grouped by
surface.

### clank/elevation/bottom_sheets

| Figma Variable Name                            | Light Value | Dark Value | Clank (Android) Equivalent |
| :--------------------------------------------- | :---------- | :--------- | :------------------------- |
| `clank/elevation/bottom_sheets/ambient/blur`   | `3`         | —          | **(none)**                 |
| `clank/elevation/bottom_sheets/ambient/color`  | `#0000001f` | —          | **(none)**                 |
| `clank/elevation/bottom_sheets/ambient/spread` | `0`         | —          | **(none)**                 |
| `clank/elevation/bottom_sheets/ambient/x`      | `0`         | —          | **(none)**                 |
| `clank/elevation/bottom_sheets/ambient/y`      | `0`         | —          | **(none)**                 |
| `clank/elevation/bottom_sheets/key/blur`       | `13`        | —          | **(none)**                 |
| `clank/elevation/bottom_sheets/key/color`      | `#0000002b` | —          | **(none)**                 |
| `clank/elevation/bottom_sheets/key/spread`     | `0`         | —          | **(none)**                 |
| `clank/elevation/bottom_sheets/key/x`          | `0`         | —          | **(none)**                 |
| `clank/elevation/bottom_sheets/key/y`          | `0`         | —          | **(none)**                 |

### clank/elevation/messages_high

| Figma Variable Name                            | Light Value | Dark Value | Clank (Android) Equivalent |
| :--------------------------------------------- | :---------- | :--------- | :------------------------- |
| `clank/elevation/messages_high/ambient/blur`   | `6`         | —          | **(none)**                 |
| `clank/elevation/messages_high/ambient/color`  | `#3c404326` | —          | **(none)**                 |
| `clank/elevation/messages_high/ambient/spread` | `0`         | —          | **(none)**                 |
| `clank/elevation/messages_high/ambient/x`      | `0`         | —          | **(none)**                 |
| `clank/elevation/messages_high/ambient/y`      | `0`         | —          | **(none)**                 |
| `clank/elevation/messages_high/key/blur`       | `12`        | —          | **(none)**                 |
| `clank/elevation/messages_high/key/color`      | `#3c40431f` | —          | **(none)**                 |
| `clank/elevation/messages_high/key/spread`     | `0`         | —          | **(none)**                 |
| `clank/elevation/messages_high/key/x`          | `0`         | —          | **(none)**                 |
| `clank/elevation/messages_high/key/y`          | `4`         | —          | **(none)**                 |

### clank/elevation/messages_low

| Figma Variable Name                           | Light Value | Dark Value | Clank (Android) Equivalent |
| :-------------------------------------------- | :---------- | :--------- | :------------------------- |
| `clank/elevation/messages_low/ambient/blur`   | `6`         | —          | **(none)**                 |
| `clank/elevation/messages_low/ambient/color`  | `#3c404326` | —          | **(none)**                 |
| `clank/elevation/messages_low/ambient/spread` | `0`         | —          | **(none)**                 |
| `clank/elevation/messages_low/ambient/x`      | `0`         | —          | **(none)**                 |
| `clank/elevation/messages_low/ambient/y`      | `0`         | —          | **(none)**                 |
| `clank/elevation/messages_low/key/blur`       | `2`         | —          | **(none)**                 |
| `clank/elevation/messages_low/key/color`      | `#3c40431f` | —          | **(none)**                 |
| `clank/elevation/messages_low/key/spread`     | `0`         | —          | **(none)**                 |
| `clank/elevation/messages_low/key/x`          | `0`         | —          | **(none)**                 |
| `clank/elevation/messages_low/key/y`          | `0`         | —          | **(none)**                 |

### clank/elevation/toolbar

| Figma Variable Name                      | Light Value | Dark Value | Clank (Android) Equivalent |
| :--------------------------------------- | :---------- | :--------- | :------------------------- |
| `clank/elevation/toolbar/ambient/blur`   | `3`         | —          | **(none)**                 |
| `clank/elevation/toolbar/ambient/color`  | `#00000033` | —          | **(none)**                 |
| `clank/elevation/toolbar/ambient/spread` | `0`         | —          | **(none)**                 |
| `clank/elevation/toolbar/ambient/x`      | `0`         | —          | **(none)**                 |
| `clank/elevation/toolbar/ambient/y`      | `0`         | —          | **(none)**                 |
| `clank/elevation/toolbar/key/blur`       | `13`        | —          | **(none)**                 |
| `clank/elevation/toolbar/key/color`      | `#0000003d` | —          | **(none)**                 |
| `clank/elevation/toolbar/key/spread`     | `0`         | —          | **(none)**                 |
| `clank/elevation/toolbar/key/x`          | `0`         | —          | **(none)**                 |
| `clank/elevation/toolbar/key/y`          | `0`         | —          | **(none)**                 |

______________________________________________________________________

## 5. Styles

Composite Figma styles (`9` text styles and `5` effect styles) that build on the
variables above.

### Text Styles

| Figma Variable Name     | Light Value                      | Dark Value | Clank (Android) Equivalent                                                            |
| :---------------------- | :------------------------------- | :--------- | :------------------------------------------------------------------------------------ |
| `buttonText`            | `Google Sans Medium 14/20`       | —          | `@style/TextAppearance.Button.Text.Filled` / `@style/TextAppearance.Button.Text.Blue` |
| `headline`              | `Google Sans Regular 22/28`      | —          | `@style/TextAppearance.Headline`                                                      |
| `headline2`             | `Google Sans Medium 18/24`       | —          | `@style/TextAppearance.Headline2`                                                     |
| `ntpFeedOnly`           | `Google Sans Regular 20/26`      | —          | **(none)**                                                                            |
| `textAccentMediumThick` | `Google Sans Medium 14/20`       | —          | `@style/TextAppearance.TextAccentMediumThick`                                         |
| `textLarge`             | `Google Sans Text Regular 16/24` | —          | `@style/TextAppearance.TextLarge`                                                     |
| `textMedium`            | `Google Sans Text Regular 14/20` | —          | `@style/TextAppearance.TextMedium`                                                    |
| `textMediumThick`       | `Google Sans Text Medium 14/20`  | —          | `@style/TextAppearance.TextMediumThick`                                               |
| `textSmall`             | `Google Sans Text Regular 12/16` | —          | `@style/TextAppearance.TextSmall`                                                     |

### Effect Styles

| Figma Variable Name    | Light Value                                               | Dark Value | Clank (Android) Equivalent                             |
| :--------------------- | :-------------------------------------------------------- | :--------- | :----------------------------------------------------- |
| `Current/alWindow`     | `#46464a33 0px 24px 24px 0px; #46464a1a 0px 0px 24px 0px` | —          | **(none)**                                             |
| `Current/bottomSheets` | `#0000001f 0px 0px 3px 0px; #0000002b 0px 0px 13px 0px`   | —          | `@dimen/default_elevation_0` (tonal surface elevation) |
| `Current/menu`         | `#3c404326 0px 0px 6px 0px; #3c40431f 0px 0px 2px 0px`    | —          | `@dimen/dropdown_elevation`                            |
| `Current/messages`     | `#3c404326 0px 0px 6px 0px; #3c40431f 0px 4px 12px 0px`   | —          | **(none)**                                             |
| `Current/toolbar`      | `#00000033 0px 0px 3px 0px; #0000003d 0px 0px 13px 0px`   | —          | **(none)**                                             |

______________________________________________________________________

## Token Resolution Pipelines

```mermaid
flowchart TD
    FigmaToken["Figma Design Token<br/>(e.g., clank/sys/color/primary)"]

    subgraph ClankAndroid ["Clank (Android)"]
        Macro["XML Macro<br/>(@macro/default_control_color_active)"]
        Attr["Theme Attribute<br/>(?attr/colorPrimary)"]
        Java["SemanticColorUtils.java<br/>getColorPrimary(context)"]
    end

    FigmaToken --> Macro --> Attr --> Java
```
