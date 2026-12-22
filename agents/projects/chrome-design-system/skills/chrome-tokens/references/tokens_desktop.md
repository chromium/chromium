# Chrome Design System Token Mappings — Desktop (Figma to C++ & CSS)

This document maps all 396 Figma design tokens cataloged in
[figma-variables-desktop.md](./figma-variables-desktop.md) to their equivalent
C++ identifiers (Views) and CSS variables (WebUI) in Chromium.

- **Light Value** and **Dark Value** are the `baseline/light` and
  `baseline/dark` modes of the Figma `🎨 Colors` collection, with aliases
  resolved. A dash (`—`) means the token has no color modes in Figma (it uses
  the same value in light and dark mode).
- Figma's dark neutrals follow Chromium's `kChromeDarkNeutrals26` palette
  (`ui/color/ref_color_mixer.cc`), which is disabled by default. Without that
  feature, some dark values differ (e.g. `surface` is `#1f1f1f`, not `#191b1f`).
  `surface-2` to `surface-5` match neither.
- **(none)** means no equivalent identifier was found in Chromium.

## Table of Contents

- [1. Colors](#1_colors) (`243` entries)
  - [desktop/sys/base-colors](#desktop_sys_base_colors) (`6`)
  - [desktop/sys/component-colors](#desktop_sys_component_colors) (`8`)
  - [desktop/sys/container-colors](#desktop_sys_container_colors) (`3`)
  - [desktop/sys/doNotUse](#desktop_sys_donotuse) (`3`)
  - [desktop/sys/error-colors](#desktop_sys_error_colors) (`4`)
  - [desktop/sys/mode string](#desktop_sys_mode-string) (`1`)
  - [desktop/sys/outline-colors](#desktop_sys_outline_colors) (`3`)
  - [desktop/sys/primary-colors](#desktop_sys_primary_colors) (`3`)
  - [desktop/sys/secondary-colors](#desktop_sys_secondary_colors) (`2`)
  - [desktop/sys/state-colors](#desktop_sys_state_colors) (`17`)
  - [desktop/sys/static-colors](#desktop_sys_static_colors) (`2`)
  - [desktop/sys/surface-colors](#desktop_sys_surface_colors) (`16`)
  - [desktop/sys/tertiary-colors](#desktop_sys_tertiary_colors) (`5`)
  - [desktop/ref/error](#desktop_ref_error) (`13`)
  - [desktop/ref/neutral](#desktop_ref_neutral) (`19`)
  - [desktop/ref/neutral-variant](#desktop_ref_neutral_variant) (`15`)
  - [desktop/ref/primary](#desktop_ref_primary) (`13`)
  - [desktop/ref/secondary](#desktop_ref_secondary) (`17`)
  - [desktop/ref/tertiary](#desktop_ref_tertiary) (`13`)
  - [desktop/ref/transparencies](#desktop_ref_transparencies) (`23`)
  - [desktop/admin/bubble](#desktop_admin_bubble) (`1`)
  - [desktop/admin/g](#desktop_admin_g) (`4`)
  - [desktop/admin/illo](#desktop_admin_illo) (`20`)
  - [desktop/admin/ntp](#desktop_admin_ntp) (`11`)
  - [desktop/admin/settings](#desktop_admin_settings) (`1`)
  - [desktop/admin/tab-groups/bookmarks-bar](#desktop_admin_tab_groups_bookmarks_bar)
    (`8`)
  - [desktop/admin/tab-groups/tab-strip](#desktop_admin_tab_groups_tab_strip)
    (`12`)
- [2. Chrome typography](#2_chrome-typography) (`35` entries)
  - [desktop/font](#desktop_font) (`2`)
  - [desktop/font_weight](#desktop_font_weight) (`3`)
  - [desktop/font_size](#desktop_font_size) (`15`)
  - [desktop/line_height](#desktop_line_height) (`15`)
- [3. Shape](#3_shape) (`34` entries)
  - [desktop/corner-radius](#desktop_corner_radius) (`12`)
  - [desktop/spacing](#desktop_spacing) (`22`)
- [4. Elevation](#4_elevation) (`50` entries)
  - [desktop/elevation/1/elevation/1](#desktop_elevation_1_elevation_1) (`10`)
  - [desktop/elevation/1/elevation/2](#desktop_elevation_1_elevation_2) (`10`)
  - [desktop/elevation/1/elevation/3](#desktop_elevation_1_elevation_3) (`10`)
  - [desktop/elevation/1/elevation/4](#desktop_elevation_1_elevation_4) (`10`)
  - [desktop/elevation/1/elevation/5](#desktop_elevation_1_elevation_5) (`10`)
- [5. Styles](#5_styles) (`34` entries)
  - [Text Styles](#text-styles) (`27`)
  - [Effect Styles](#effect-styles) (`5`)
  - [Paint Styles](#paint-styles) (`2`)
- [Token Resolution Pipelines](#token-resolution-pipelines)

______________________________________________________________________

## 1. Colors

Variables from the `🎨 Colors` collection (243 active variables; the 5
`desktop/ref/neutral-surface/*` variables are skipped for now).

### desktop/sys/base-colors

| Figma Variable Name                               | Light Value | Dark Value | C++ Equivalent Identifier            | CSS Equivalent Identifier             |
| :------------------------------------------------ | :---------- | :--------- | :----------------------------------- | :------------------------------------ |
| `desktop/sys/base-colors/base`                    | `#ffffff`   | `#363840`  | `ui::kColorSysBase`                  | `--color-sys-base`                    |
| `desktop/sys/base-colors/base-container`          | `#edf2fa`   | `#22242a`  | `ui::kColorSysBaseContainer`         | `--color-sys-base-container`          |
| `desktop/sys/base-colors/base-container-elevated` | `#ffffff`   | `#363840`  | `ui::kColorSysBaseContainerElevated` | `--color-sys-base-container-elevated` |
| `desktop/sys/base-colors/base-container-nav`      | `#edf2fa`   | `#a8c7fa`  | **(none)**                           | **(none)**                            |
| `desktop/sys/base-colors/base-tonal-container`    | `#d3e3fd`   | `#001d35`  | `ui::kColorSysBaseTonalContainer`    | `--color-sys-base-tonal-container`    |
| `desktop/sys/base-colors/on-base-tonal-container` | `#041e49`   | `#c2e7ff`  | `ui::kColorSysOnBaseTonalContainer`  | `--color-sys-on-base-tonal-container` |

### desktop/sys/component-colors

| Figma Variable Name                                        | Light Value | Dark Value | C++ Equivalent Identifier       | CSS Equivalent Identifier       |
| :--------------------------------------------------------- | :---------- | :--------- | :------------------------------ | :------------------------------ |
| `desktop/sys/component-colors/divider`                     | `#d3e3fd`   | `#4e5059`  | `ui::kColorSysDivider`          | `--color-sys-divider`           |
| `desktop/sys/component-colors/header`                      | `#d3e3fd`   | `#1c1e22`  | `ui::kColorSysHeader`           | `--color-sys-header`            |
| `desktop/sys/component-colors/header-container`            | `#ecf3fe`   | `#363840`  | `ui::kColorSysHeaderContainer`  | `--color-sys-header-container`  |
| `desktop/sys/component-colors/omnibox-container`           | `#edf2fa`   | `#22242a`  | `ui::kColorSysOmniboxContainer` | `--color-sys-omnibox-container` |
| `desktop/sys/component-colors/on-header-divider`           | `#a8c7fa`   | `#363840`  | `ui::kColorSysOnHeaderDivider`  | `--color-sys-on-header-divider` |
| `desktop/sys/component-colors/on-header-primary`           | `#0b57d0`   | `#a8c7fa`  | `ui::kColorSysOnHeaderPrimary`  | `--color-sys-on-header-primary` |
| `desktop/sys/component-colors/side-navigation-icon-active` | `#0b57d0`   | `#000000`  | **(none)**                      | **(none)**                      |
| `desktop/sys/component-colors/side-navigation-text-active` | `#0b57d0`   | `#22242a`  | **(none)**                      | **(none)**                      |

### desktop/sys/container-colors

| Figma Variable Name                               | Light Value | Dark Value | C++ Equivalent Identifier       | CSS Equivalent Identifier        |
| :------------------------------------------------ | :---------- | :--------- | :------------------------------ | :------------------------------- |
| `desktop/sys/container-colors/neutral-container`  | `#f2f2f2`   | `#22242a`  | `ui::kColorSysNeutralContainer` | `--color-sys-neutral-container`  |
| `desktop/sys/container-colors/on-tonal-container` | `#041e49`   | `#c2e7ff`  | `ui::kColorSysOnTonalContainer` | `--color-sys-on-tonal-container` |
| `desktop/sys/container-colors/tonal-container`    | `#d3e3fd`   | `#004a77`  | `ui::kColorSysTonalContainer`   | `--color-sys-tonal-container`    |

### desktop/sys/doNotUse

| Figma Variable Name                         | Light Value | Dark Value | C++ Equivalent Identifier         | CSS Equivalent Identifier          |
| :------------------------------------------ | :---------- | :--------- | :-------------------------------- | :--------------------------------- |
| `desktop/sys/doNotUse/on-surface-secondary` | `#474747`   | `#c2c3cc`  | `ui::kColorSysOnSurfaceSecondary` | `--color-sys-on-surface-secondary` |
| `desktop/sys/doNotUse/on-surface-variant`   | `#444746`   | `#c4c6d0`  | `ui::kColorSysOnSurfaceVariant`   | `--color-sys-on-surface-variant`   |
| `desktop/sys/doNotUse/surface-variant`      | `#e1e3e1`   | `#44474e`  | `ui::kColorSysSurfaceVariant`     | `--color-sys-surface-variant`      |

### desktop/sys/error-colors

| Figma Variable Name                           | Light Value | Dark Value | C++ Equivalent Identifier       | CSS Equivalent Identifier        |
| :-------------------------------------------- | :---------- | :--------- | :------------------------------ | :------------------------------- |
| `desktop/sys/error-colors/error`              | `#b3261e`   | `#f2b8b5`  | `ui::kColorSysError`            | `--color-sys-error`              |
| `desktop/sys/error-colors/error-container`    | `#f9dedc`   | `#8c1d18`  | `ui::kColorSysErrorContainer`   | `--color-sys-error-container`    |
| `desktop/sys/error-colors/on-error`           | `#ffffff`   | `#601410`  | `ui::kColorSysOnError`          | `--color-sys-on-error`           |
| `desktop/sys/error-colors/on-error-container` | `#410e0b`   | `#f9dedc`  | `ui::kColorSysOnErrorContainer` | `--color-sys-on-error-container` |

### desktop/sys/mode string

| Figma Variable Name            | Light Value | Dark Value | C++ Equivalent Identifier | CSS Equivalent Identifier |
| :----------------------------- | :---------- | :--------- | :------------------------ | :------------------------ |
| `desktop/sys/mode string/mode` | `Light`     | `Dark`     | **(none)**                | **(none)**                |

### desktop/sys/outline-colors

| Figma Variable Name                          | Light Value | Dark Value | C++ Equivalent Identifier     | CSS Equivalent Identifier     |
| :------------------------------------------- | :---------- | :--------- | :---------------------------- | :---------------------------- |
| `desktop/sys/outline-colors/neutral-outline` | `#c7c7c7`   | `#656773`  | `ui::kColorSysNeutralOutline` | `--color-sys-neutral-outline` |
| `desktop/sys/outline-colors/outline`         | `#747775`   | `#8e9099`  | `ui::kColorSysOutline`        | `--color-sys-outline`         |
| `desktop/sys/outline-colors/tonal-outline`   | `#a8c7fa`   | `#047db7`  | `ui::kColorSysTonalOutline`   | `--color-sys-tonal-outline`   |

### desktop/sys/primary-colors

| Figma Variable Name                           | Light Value | Dark Value | C++ Equivalent Identifier      | CSS Equivalent Identifier      |
| :-------------------------------------------- | :---------- | :--------- | :----------------------------- | :----------------------------- |
| `desktop/sys/primary-colors/gradient-primary` | `#d3e3fd`   | `#0842a0`  | `ui::kColorSysGradientPrimary` | `--color-sys-gradient-primary` |
| `desktop/sys/primary-colors/on-primary`       | `#ffffff`   | `#062e6f`  | `ui::kColorSysOnPrimary`       | `--color-sys-on-primary`       |
| `desktop/sys/primary-colors/primary`          | `#0b57d0`   | `#a8c7fa`  | `ui::kColorSysPrimary`         | `--color-sys-primary`          |

### desktop/sys/secondary-colors

| Figma Variable Name                         | Light Value | Dark Value | C++ Equivalent Identifier  | CSS Equivalent Identifier  |
| :------------------------------------------ | :---------- | :--------- | :------------------------- | :------------------------- |
| `desktop/sys/secondary-colors/on-secondary` | `#ffffff`   | `#003355`  | `ui::kColorSysOnSecondary` | `--color-sys-on-secondary` |
| `desktop/sys/secondary-colors/secondary`    | `#00639b`   | `#7fcfff`  | `ui::kColorSysSecondary`   | `--color-sys-secondary`    |

### desktop/sys/state-colors

| Figma Variable Name                                            | Light Value | Dark Value  | C++ Equivalent Identifier                      | CSS Equivalent Identifier                                   |
| :------------------------------------------------------------- | :---------- | :---------- | :--------------------------------------------- | :---------------------------------------------------------- |
| `desktop/sys/state-colors/state-disabled`                      | `#1f1f1f61` | `#e3e3e361` | `ui::kColorSysStateDisabled`                   | `--color-sys-state-disabled`                                |
| `desktop/sys/state-colors/state-disabled-container`            | `#1f1f1f1f` | `#e3e3e31f` | `ui::kColorSysStateDisabledContainer`          | `--color-sys-state-disabled-container`                      |
| `desktop/sys/state-colors/state-focus-highlight`               | `#1f1f1f0f` | `#fdfcfb1a` | `ui::kColorSysStateFocusHighlight`             | `--color-sys-state-focus-highlight`                         |
| `desktop/sys/state-colors/state-focus-ring`                    | `#0b57d0`   | `#a8c7fa`   | `ui::kColorSysStateFocusRing`                  | `--color-sys-state-focus-ring` / `--cr-focus-outline-color` |
| `desktop/sys/state-colors/state-header-hover`                  | `#a8c7fa`   | `#004a77`   | `ui::kColorSysStateHeaderHover`                | `--color-sys-state-header-hover`                            |
| `desktop/sys/state-colors/state-hover-bright-blend-protection` | `#1f1f1f0f` | `#fdfcfb29` | `ui::kColorSysStateHoverBrightBlendProtection` | `--color-sys-state-hover-bright-blend-protection`           |
| `desktop/sys/state-colors/state-hover-dim-blend-protection`    | `#062e6f2e` | `#fdfcfb1a` | `ui::kColorSysStateHoverDimBlendProtection`    | `--color-sys-state-hover-dim-blend-protection`              |
| `desktop/sys/state-colors/state-hover-on-prominent`            | `#fdfcfb1a` | `#1f1f1f0f` | `ui::kColorSysStateHoverOnProminent`           | `--color-sys-state-hover-on-prominent`                      |
| `desktop/sys/state-colors/state-hover-on-subtle`               | `#1f1f1f0f` | `#fdfcfb1a` | `ui::kColorSysStateHoverOnSubtle`              | `--color-sys-state-hover-on-subtle`                         |
| `desktop/sys/state-colors/state-inactive-ring`                 | `#062e6f8c` | `#ababab8c` | `ui::kColorSysStateInactiveRing`               | `--color-sys-state-inactive-ring`                           |
| `desktop/sys/state-colors/state-on-header-hover`               | `#062e6f`   | `#c2e7ff`   | `ui::kColorSysStateOnHeaderHover`              | `--color-sys-state-on-header-hover`                         |
| `desktop/sys/state-colors/state-on-text-highlight`             | `#ffffff`   | `#000000`   | `ui::kColorSysStateOnTextHighlight`            | `--color-sys-state-on-text-highlight`                       |
| `desktop/sys/state-colors/state-ripple-neutral-on-prominent`   | `#fdfcfb29` | `#1f1f1f1f` | `ui::kColorSysStateRippleNeutralOnProminent`   | `--color-sys-state-ripple-neutral-on-prominent`             |
| `desktop/sys/state-colors/state-ripple-neutral-on-subtle`      | `#1f1f1f14` | `#fdfcfb29` | `ui::kColorSysStateRippleNeutralOnSubtle`      | `--color-sys-state-ripple-neutral-on-subtle`                |
| `desktop/sys/state-colors/state-ripple-primary`                | `#7cacf852` | `#4c8df652` | `ui::kColorSysStateRipplePrimary`              | `--color-sys-state-ripple-primary`                          |
| `desktop/sys/state-colors/state-scrim`                         | `#00000099` | `#00000099` | `ui::kColorSysStateScrim`                      | `--color-sys-state-scrim`                                   |
| `desktop/sys/state-colors/state-text-highlight`                | `#0b57d0`   | `#a8c7fa`   | `ui::kColorSysStateTextHighlight`              | `--color-sys-state-text-highlight`                          |

### desktop/sys/static-colors

| Figma Variable Name               | Light Value | Dark Value | C++ Equivalent Identifier | CSS Equivalent Identifier |
| :-------------------------------- | :---------- | :--------- | :------------------------ | :------------------------ |
| `desktop/sys/static-colors/black` | `#000000`   | `#000000`  | `ui::kColorSysBlack`      | `--color-sys-black`       |
| `desktop/sys/static-colors/white` | `#ffffff`   | `#ffffff`  | `ui::kColorSysWhite`      | `--color-sys-white`       |

### desktop/sys/surface-colors

| Figma Variable Name                                  | Light Value | Dark Value  | C++ Equivalent Identifier            | CSS Equivalent Identifier             |
| :--------------------------------------------------- | :---------- | :---------- | :----------------------------------- | :------------------------------------ |
| `desktop/sys/surface-colors/inverse-on-surface`      | `#f2f2f2`   | `#191b1f`   | `ui::kColorSysInverseOnSurface`      | `--color-sys-inverse-on-surface`      |
| `desktop/sys/surface-colors/inverse-primary`         | `#a8c7fa`   | `#0b57d0`   | `ui::kColorSysInversePrimary`        | `--color-sys-inverse-primary`         |
| `desktop/sys/surface-colors/inverse-surface`         | `#303030`   | `#dadbe5`   | `ui::kColorSysInverseSurface`        | `--color-sys-inverse-surface`         |
| `desktop/sys/surface-colors/inverse-surface-primary` | `#062e6f`   | `#ecf3fe`   | `ui::kColorSysInverseSurfacePrimary` | `--color-sys-inverse-surface-primary` |
| `desktop/sys/surface-colors/on-surface`              | `#1f1f1f`   | `#dadbe5`   | `ui::kColorSysOnSurface`             | `--color-sys-on-surface`              |
| `desktop/sys/surface-colors/on-surface-primary`      | `#041e49`   | `#d3e3fd`   | `ui::kColorSysOnSurfacePrimary`      | `--color-sys-on-surface-primary`      |
| `desktop/sys/surface-colors/on-surface-subtle`       | `#474747`   | `#c2c3cc`   | `ui::kColorSysOnSurfaceSubtle`       | `--color-sys-on-surface-subtle`       |
| `desktop/sys/surface-colors/shadow`                  | `#000000`   | `#000000`   | `ui::kColorSysShadow`                | `--color-sys-shadow`                  |
| `desktop/sys/surface-colors/surface`                 | `#ffffff`   | `#191b1f`   | `ui::kColorSysSurface`               | `--color-sys-surface`                 |
| `desktop/sys/surface-colors/surface-1`               | `#f8fafd`   | `#22242a`   | `ui::kColorSysSurface1`              | `--color-sys-surface1`                |
| `desktop/sys/surface-colors/surface-2`               | `#f3f6fc`   | `#363840`   | `ui::kColorSysSurface2`              | `--color-sys-surface2`                |
| `desktop/sys/surface-colors/surface-3`               | `#eff3fa`   | `#42444d`   | `ui::kColorSysSurface3`              | `--color-sys-surface3`                |
| `desktop/sys/surface-colors/surface-4`               | `#edf2fa`   | `#4e5059`   | `ui::kColorSysSurface4`              | `--color-sys-surface4`                |
| `desktop/sys/surface-colors/surface-5`               | `#eaf0f9`   | `#656773`   | `ui::kColorSysSurface5`              | `--color-sys-surface5`                |
| `desktop/sys/surface-colors/surface-transparent`     | `#ffffff00` | `#1f1f1f00` | **(none)**                           | **(none)**                            |
| `desktop/sys/surface-colors/surface-variant`         | `#e1e3e1`   | `#44474e`   | `ui::kColorSysSurfaceVariant`        | `--color-sys-surface-variant`         |

### desktop/sys/tertiary-colors

| Figma Variable Name                                 | Light Value | Dark Value | C++ Equivalent Identifier          | CSS Equivalent Identifier           |
| :-------------------------------------------------- | :---------- | :--------- | :--------------------------------- | :---------------------------------- |
| `desktop/sys/tertiary-colors/gradient-tertiary`     | `#e7f8ed`   | `#0f5223`  | `ui::kColorSysGradientTertiary`    | `--color-sys-gradient-tertiary`     |
| `desktop/sys/tertiary-colors/on-tertiary`           | `#ffffff`   | `#0a3818`  | `ui::kColorSysOnTertiary`          | `--color-sys-on-tertiary`           |
| `desktop/sys/tertiary-colors/on-tertiary-container` | `#072711`   | `#c4eed0`  | `ui::kColorSysOnTertiaryContainer` | `--color-sys-on-tertiary-container` |
| `desktop/sys/tertiary-colors/tertiary`              | `#146c2e`   | `#6dd58c`  | `ui::kColorSysTertiary`            | `--color-sys-tertiary`              |
| `desktop/sys/tertiary-colors/tertiary-container`    | `#c4eed0`   | `#0f5223`  | `ui::kColorSysTertiaryContainer`   | `--color-sys-tertiary-container`    |

### desktop/ref/error

| Figma Variable Name           | Light Value | Dark Value | C++ Equivalent Identifier | CSS Equivalent Identifier |
| :---------------------------- | :---------- | :--------- | :------------------------ | :------------------------ |
| `desktop/ref/error/error-0`   | `#000000`   | `#000000`  | `ui::kColorRefError0`     | `--color-ref-error0`      |
| `desktop/ref/error/error-10`  | `#410e0b`   | `#410e0b`  | `ui::kColorRefError10`    | `--color-ref-error10`     |
| `desktop/ref/error/error-20`  | `#601410`   | `#601410`  | `ui::kColorRefError20`    | `--color-ref-error20`     |
| `desktop/ref/error/error-30`  | `#8c1d18`   | `#8c1d18`  | `ui::kColorRefError30`    | `--color-ref-error30`     |
| `desktop/ref/error/error-40`  | `#b3261e`   | `#b3261e`  | `ui::kColorRefError40`    | `--color-ref-error40`     |
| `desktop/ref/error/error-50`  | `#dc362e`   | `#dc362e`  | `ui::kColorRefError50`    | `--color-ref-error50`     |
| `desktop/ref/error/error-60`  | `#e46962`   | `#e46962`  | `ui::kColorRefError60`    | `--color-ref-error60`     |
| `desktop/ref/error/error-70`  | `#ec928e`   | `#ec928e`  | `ui::kColorRefError70`    | `--color-ref-error70`     |
| `desktop/ref/error/error-80`  | `#f2b8b5`   | `#f2b8b5`  | `ui::kColorRefError80`    | `--color-ref-error80`     |
| `desktop/ref/error/error-90`  | `#f9dedc`   | `#f9dedc`  | `ui::kColorRefError90`    | `--color-ref-error90`     |
| `desktop/ref/error/error-95`  | `#fceeee`   | `#fceeee`  | `ui::kColorRefError95`    | `--color-ref-error95`     |
| `desktop/ref/error/error-99`  | `#fffbf9`   | `#fffbf9`  | `ui::kColorRefError99`    | `--color-ref-error99`     |
| `desktop/ref/error/error-100` | `#ffffff`   | `#ffffff`  | `ui::kColorRefError100`   | `--color-ref-error100`    |

### desktop/ref/neutral

| Figma Variable Name               | Light Value | Dark Value | C++ Equivalent Identifier | CSS Equivalent Identifier |
| :-------------------------------- | :---------- | :--------- | :------------------------ | :------------------------ |
| `desktop/ref/neutral/neutral-0`   | `#000000`   | `#000000`  | `ui::kColorRefNeutral0`   | `--color-ref-neutral0`    |
| `desktop/ref/neutral/neutral-10`  | `#1f1f1f`   | `#191b1f`  | `ui::kColorRefNeutral10`  | `--color-ref-neutral10`   |
| `desktop/ref/neutral/neutral-11`  | `#1c1c14`   | `#181c20`  | **(none)**                | **(none)**                |
| `desktop/ref/neutral/neutral-12`  | `#1f2020`   | `#1c1e22`  | `ui::kColorRefNeutral12`  | `--color-ref-neutral12`   |
| `desktop/ref/neutral/neutral-15`  | `#282828`   | `#22242a`  | `ui::kColorRefNeutral15`  | `--color-ref-neutral15`   |
| `desktop/ref/neutral/neutral-20`  | `#303030`   | `#272a30`  | `ui::kColorRefNeutral20`  | `--color-ref-neutral20`   |
| `desktop/ref/neutral/neutral-25`  | `#3c3c3c`   | `#363840`  | `ui::kColorRefNeutral25`  | `--color-ref-neutral25`   |
| `desktop/ref/neutral/neutral-30`  | `#474747`   | `#42444d`  | `ui::kColorRefNeutral30`  | `--color-ref-neutral30`   |
| `desktop/ref/neutral/neutral-40`  | `#5e5e5e`   | `#4e5059`  | `ui::kColorRefNeutral40`  | `--color-ref-neutral40`   |
| `desktop/ref/neutral/neutral-50`  | `#757575`   | `#656773`  | `ui::kColorRefNeutral50`  | `--color-ref-neutral50`   |
| `desktop/ref/neutral/neutral-60`  | `#8f8f8f`   | `#7f818c`  | `ui::kColorRefNeutral60`  | `--color-ref-neutral60`   |
| `desktop/ref/neutral/neutral-70`  | `#ababab`   | `#a0a2ab`  | `ui::kColorRefNeutral70`  | `--color-ref-neutral70`   |
| `desktop/ref/neutral/neutral-80`  | `#c7c7c7`   | `#c2c3cc`  | `ui::kColorRefNeutral80`  | `--color-ref-neutral80`   |
| `desktop/ref/neutral/neutral-90`  | `#e3e3e3`   | `#dadbe5`  | `ui::kColorRefNeutral90`  | `--color-ref-neutral90`   |
| `desktop/ref/neutral/neutral-94`  | `#efeded`   | `#e5e7f0`  | `ui::kColorRefNeutral94`  | `--color-ref-neutral94`   |
| `desktop/ref/neutral/neutral-95`  | `#f2f2f2`   | `#e8eaf2`  | `ui::kColorRefNeutral95`  | `--color-ref-neutral95`   |
| `desktop/ref/neutral/neutral-98`  | `#faf9f8`   | `#f7f8fa`  | `ui::kColorRefNeutral98`  | `--color-ref-neutral98`   |
| `desktop/ref/neutral/neutral-99`  | `#fdfcfb`   | `#f9fafc`  | `ui::kColorRefNeutral99`  | `--color-ref-neutral99`   |
| `desktop/ref/neutral/neutral-100` | `#ffffff`   | `#ffffff`  | `ui::kColorRefNeutral100` | `--color-ref-neutral100`  |

### desktop/ref/neutral-variant

| Figma Variable Name                               | Light Value | Dark Value | C++ Equivalent Identifier        | CSS Equivalent Identifier        |
| :------------------------------------------------ | :---------- | :--------- | :------------------------------- | :------------------------------- |
| `desktop/ref/neutral-variant/neutral-variant-0`   | `#000000`   | `#000000`  | `ui::kColorRefNeutralVariant0`   | `--color-ref-neutral-variant0`   |
| `desktop/ref/neutral-variant/neutral-variant-10`  | `#191d1c`   | `#181c22`  | `ui::kColorRefNeutralVariant10`  | `--color-ref-neutral-variant10`  |
| `desktop/ref/neutral-variant/neutral-variant-15`  | `#232726`   | `#23262c`  | `ui::kColorRefNeutralVariant15`  | `--color-ref-neutral-variant15`  |
| `desktop/ref/neutral-variant/neutral-variant-20`  | `#2d312f`   | `#2d3038`  | `ui::kColorRefNeutralVariant20`  | `--color-ref-neutral-variant20`  |
| `desktop/ref/neutral-variant/neutral-variant-30`  | `#444746`   | `#44474e`  | `ui::kColorRefNeutralVariant30`  | `--color-ref-neutral-variant30`  |
| `desktop/ref/neutral-variant/neutral-variant-40`  | `#5c5f5e`   | `#5b5e66`  | `ui::kColorRefNeutralVariant40`  | `--color-ref-neutral-variant40`  |
| `desktop/ref/neutral-variant/neutral-variant-50`  | `#747775`   | `#74777f`  | `ui::kColorRefNeutralVariant50`  | `--color-ref-neutral-variant50`  |
| `desktop/ref/neutral-variant/neutral-variant-60`  | `#8e918f`   | `#8e9099`  | `ui::kColorRefNeutralVariant60`  | `--color-ref-neutral-variant60`  |
| `desktop/ref/neutral-variant/neutral-variant-70`  | `#a9acaa`   | `#a9abb4`  | `ui::kColorRefNeutralVariant70`  | `--color-ref-neutral-variant70`  |
| `desktop/ref/neutral-variant/neutral-variant-80`  | `#c4c7c5`   | `#c4c6d0`  | `ui::kColorRefNeutralVariant80`  | `--color-ref-neutral-variant80`  |
| `desktop/ref/neutral-variant/neutral-variant-90`  | `#e1e3e1`   | `#ebedf7`  | `ui::kColorRefNeutralVariant90`  | `--color-ref-neutral-variant90`  |
| `desktop/ref/neutral-variant/neutral-variant-94`  | `#e5e3d6`   | `#e5e7f0`  | **(none)**                       | **(none)**                       |
| `desktop/ref/neutral-variant/neutral-variant-95`  | `#eff2ef`   | `#f9f9ff`  | `ui::kColorRefNeutralVariant95`  | `--color-ref-neutral-variant95`  |
| `desktop/ref/neutral-variant/neutral-variant-99`  | `#fafdfb`   | `#fdfbff`  | `ui::kColorRefNeutralVariant99`  | `--color-ref-neutral-variant99`  |
| `desktop/ref/neutral-variant/neutral-variant-100` | `#ffffff`   | `#ffffff`  | `ui::kColorRefNeutralVariant100` | `--color-ref-neutral-variant100` |

### desktop/ref/primary

| Figma Variable Name               | Light Value | Dark Value | C++ Equivalent Identifier | CSS Equivalent Identifier |
| :-------------------------------- | :---------- | :--------- | :------------------------ | :------------------------ |
| `desktop/ref/primary/primary-0`   | `#000000`   | `#000000`  | `ui::kColorRefPrimary0`   | `--color-ref-primary0`    |
| `desktop/ref/primary/primary-10`  | `#041e49`   | `#041e49`  | `ui::kColorRefPrimary10`  | `--color-ref-primary10`   |
| `desktop/ref/primary/primary-20`  | `#062e6f`   | `#062e6f`  | `ui::kColorRefPrimary20`  | `--color-ref-primary20`   |
| `desktop/ref/primary/primary-30`  | `#0842a0`   | `#0842a0`  | `ui::kColorRefPrimary30`  | `--color-ref-primary30`   |
| `desktop/ref/primary/primary-40`  | `#0b57d0`   | `#0b57d0`  | `ui::kColorRefPrimary40`  | `--color-ref-primary40`   |
| `desktop/ref/primary/primary-50`  | `#1b6ef3`   | `#1b6ef3`  | `ui::kColorRefPrimary50`  | `--color-ref-primary50`   |
| `desktop/ref/primary/primary-60`  | `#4c8df6`   | `#4c8df6`  | `ui::kColorRefPrimary60`  | `--color-ref-primary60`   |
| `desktop/ref/primary/primary-70`  | `#7cacf8`   | `#7cacf8`  | `ui::kColorRefPrimary70`  | `--color-ref-primary70`   |
| `desktop/ref/primary/primary-80`  | `#a8c7fa`   | `#a8c7fa`  | `ui::kColorRefPrimary80`  | `--color-ref-primary80`   |
| `desktop/ref/primary/primary-90`  | `#d3e3fd`   | `#d3e3fd`  | `ui::kColorRefPrimary90`  | `--color-ref-primary90`   |
| `desktop/ref/primary/primary-95`  | `#ecf3fe`   | `#ecf3fe`  | `ui::kColorRefPrimary95`  | `--color-ref-primary95`   |
| `desktop/ref/primary/primary-99`  | `#fafbff`   | `#fafbff`  | `ui::kColorRefPrimary99`  | `--color-ref-primary99`   |
| `desktop/ref/primary/primary-100` | `#ffffff`   | `#ffffff`  | `ui::kColorRefPrimary100` | `--color-ref-primary100`  |

### desktop/ref/secondary

| Figma Variable Name                   | Light Value | Dark Value | C++ Equivalent Identifier   | CSS Equivalent Identifier  |
| :------------------------------------ | :---------- | :--------- | :-------------------------- | :------------------------- |
| `desktop/ref/secondary/secondary-0`   | `#000000`   | `#000000`  | `ui::kColorRefSecondary0`   | `--color-ref-secondary0`   |
| `desktop/ref/secondary/secondary-10`  | `#001d35`   | `#001d35`  | `ui::kColorRefSecondary10`  | `--color-ref-secondary10`  |
| `desktop/ref/secondary/secondary-12`  | `#002238`   | `#002238`  | `ui::kColorRefSecondary12`  | `--color-ref-secondary12`  |
| `desktop/ref/secondary/secondary-15`  | `#002845`   | `#002845`  | `ui::kColorRefSecondary15`  | `--color-ref-secondary15`  |
| `desktop/ref/secondary/secondary-20`  | `#003355`   | `#003355`  | `ui::kColorRefSecondary20`  | `--color-ref-secondary20`  |
| `desktop/ref/secondary/secondary-25`  | `#003f66`   | `#003f66`  | `ui::kColorRefSecondary25`  | `--color-ref-secondary25`  |
| `desktop/ref/secondary/secondary-30`  | `#004a77`   | `#004a77`  | `ui::kColorRefSecondary30`  | `--color-ref-secondary30`  |
| `desktop/ref/secondary/secondary-35`  | `#005789`   | `#005789`  | `ui::kColorRefSecondary35`  | `--color-ref-secondary35`  |
| `desktop/ref/secondary/secondary-40`  | `#00639b`   | `#00639b`  | `ui::kColorRefSecondary40`  | `--color-ref-secondary40`  |
| `desktop/ref/secondary/secondary-50`  | `#047db7`   | `#047db7`  | `ui::kColorRefSecondary50`  | `--color-ref-secondary50`  |
| `desktop/ref/secondary/secondary-60`  | `#3998d3`   | `#3998d3`  | `ui::kColorRefSecondary60`  | `--color-ref-secondary60`  |
| `desktop/ref/secondary/secondary-70`  | `#5ab3f0`   | `#5ab3f0`  | `ui::kColorRefSecondary70`  | `--color-ref-secondary70`  |
| `desktop/ref/secondary/secondary-80`  | `#7fcfff`   | `#7fcfff`  | `ui::kColorRefSecondary80`  | `--color-ref-secondary80`  |
| `desktop/ref/secondary/secondary-90`  | `#c2e7ff`   | `#c2e7ff`  | `ui::kColorRefSecondary90`  | `--color-ref-secondary90`  |
| `desktop/ref/secondary/secondary-95`  | `#dff3ff`   | `#dff3ff`  | `ui::kColorRefSecondary95`  | `--color-ref-secondary95`  |
| `desktop/ref/secondary/secondary-99`  | `#f7fcff`   | `#f7fcff`  | `ui::kColorRefSecondary99`  | `--color-ref-secondary99`  |
| `desktop/ref/secondary/secondary-100` | `#ffffff`   | `#ffffff`  | `ui::kColorRefSecondary100` | `--color-ref-secondary100` |

### desktop/ref/tertiary

| Figma Variable Name                 | Light Value | Dark Value | C++ Equivalent Identifier  | CSS Equivalent Identifier |
| :---------------------------------- | :---------- | :--------- | :------------------------- | :------------------------ |
| `desktop/ref/tertiary/tertiary-0`   | `#000000`   | `#000000`  | `ui::kColorRefTertiary0`   | `--color-ref-tertiary0`   |
| `desktop/ref/tertiary/tertiary-10`  | `#072711`   | `#072711`  | `ui::kColorRefTertiary10`  | `--color-ref-tertiary10`  |
| `desktop/ref/tertiary/tertiary-20`  | `#0a3818`   | `#0a3818`  | `ui::kColorRefTertiary20`  | `--color-ref-tertiary20`  |
| `desktop/ref/tertiary/tertiary-30`  | `#0f5223`   | `#0f5223`  | `ui::kColorRefTertiary30`  | `--color-ref-tertiary30`  |
| `desktop/ref/tertiary/tertiary-40`  | `#146c2e`   | `#146c2e`  | `ui::kColorRefTertiary40`  | `--color-ref-tertiary40`  |
| `desktop/ref/tertiary/tertiary-50`  | `#198639`   | `#198639`  | `ui::kColorRefTertiary50`  | `--color-ref-tertiary50`  |
| `desktop/ref/tertiary/tertiary-60`  | `#1ea446`   | `#1ea446`  | `ui::kColorRefTertiary60`  | `--color-ref-tertiary60`  |
| `desktop/ref/tertiary/tertiary-70`  | `#37be5f`   | `#37be5f`  | `ui::kColorRefTertiary70`  | `--color-ref-tertiary70`  |
| `desktop/ref/tertiary/tertiary-80`  | `#6dd58c`   | `#6dd58c`  | `ui::kColorRefTertiary80`  | `--color-ref-tertiary80`  |
| `desktop/ref/tertiary/tertiary-90`  | `#c4eed0`   | `#c4eed0`  | `ui::kColorRefTertiary90`  | `--color-ref-tertiary90`  |
| `desktop/ref/tertiary/tertiary-95`  | `#e7f8ed`   | `#e7f8ed`  | `ui::kColorRefTertiary95`  | `--color-ref-tertiary95`  |
| `desktop/ref/tertiary/tertiary-99`  | `#f2ffee`   | `#f2ffee`  | `ui::kColorRefTertiary99`  | `--color-ref-tertiary99`  |
| `desktop/ref/tertiary/tertiary-100` | `#ffffff`   | `#ffffff`  | `ui::kColorRefTertiary100` | `--color-ref-tertiary100` |

### desktop/ref/transparencies

| Figma Variable Name                                 | Light Value | Dark Value  | C++ Equivalent Identifier | CSS Equivalent Identifier |
| :-------------------------------------------------- | :---------- | :---------- | :------------------------ | :------------------------ |
| `desktop/ref/transparencies/neutra-10-38%`          | `#1f1f1f61` | `#1f1f1f61` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/neutral-10-0%`          | `#1f1f1f00` | `#1f1f1f00` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/neutral-10-6%`          | `#1f1f1f0f` | `#1f1f1f0f` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/neutral-10-8%`          | `#1f1f1f14` | `#1f1f1f14` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/neutral-10-12%`         | `#1f1f1f1f` | `#1f1f1f1f` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/neutral-11-6%`          | `#1c1c140f` | `#1c1c140f` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/neutral-11-8%`          | `#1c1c1414` | `#1c1c1414` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/neutral-11-12%`         | `#1c1c141f` | `#1c1c141f` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/neutral-70-55%`         | `#ababab8c` | `#ababab8c` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/neutral-99-0%`          | `#fdfcfb00` | `#fdfcfb00` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/neutral-99-10%`         | `#fdfcfb1a` | `#fdfcfb1a` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/neutral-99-16%`         | `#fdfcfb29` | `#fdfcfb29` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/neutral-100-0%`         | `#ffffff00` | `#ffffff00` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/neutral-variant-94-12%` | `#e5e3d61f` | `#e5e3d61f` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/neutral-variant-94-38%` | `#e5e3d661` | `#e5e3d661` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/primary-0-60%`          | `#00000099` | `#00000099` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/primary-20-18%`         | `#062e6f2e` | `#062e6f2e` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/primary-20-55%`         | `#062e6f8c` | `#062e6f8c` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/primary-60-32%`         | `#4c8df652` | `#4c8df652` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/primary-70-32%`         | `#7cacf852` | `#7cacf852` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/primary-70-55%`         | `#7cacf88c` | `#7cacf88c` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/primary-90-12%`         | `#e3e3e31f` | `#e3e3e31f` | **(none)**                | **(none)**                |
| `desktop/ref/transparencies/primary-90-38%`         | `#e3e3e361` | `#e3e3e361` | **(none)**                | **(none)**                |

### desktop/admin/bubble

| Figma Variable Name                    | Light Value | Dark Value | C++ Equivalent Identifier | CSS Equivalent Identifier |
| :------------------------------------- | :---------- | :--------- | :------------------------ | :------------------------ |
| `desktop/admin/bubble/google_tranlate` | `#5f6369`   | `#5f6369`  | **(none)**                | **(none)**                |

### desktop/admin/g

| Figma Variable Name      | Light Value | Dark Value | C++ Equivalent Identifier | CSS Equivalent Identifier |
| :----------------------- | :---------- | :--------- | :------------------------ | :------------------------ |
| `desktop/admin/g/blue`   | `#4285f4`   | `#4285f4`  | `gfx::kGoogleBlue500`     | `--google-blue-500`       |
| `desktop/admin/g/green`  | `#34a853`   | `#34a853`  | `gfx::kGoogleGreen500`    | `--google-green-500`      |
| `desktop/admin/g/red`    | `#ea4335`   | `#ea4335`  | `gfx::kGoogleRed500`      | `--google-red-500`        |
| `desktop/admin/g/yellow` | `#fbbc05`   | `#fbbc05`  | `gfx::kGoogleYellow500`   | `--google-yellow-500`     |

### desktop/admin/illo

| Figma Variable Name                      | Light Value | Dark Value | C++ Equivalent Identifier        | CSS Equivalent Identifier         |
| :--------------------------------------- | :---------- | :--------- | :------------------------------- | :-------------------------------- |
| `desktop/admin/illo/illo-neutral-high`   | `#757575`   | `#7f818c`  | `ui::kColorSysIlloNeutralHigh`   | `--color-sys-illo-neutral-high`   |
| `desktop/admin/illo/illo-neutral-low`    | `#e3e3e3`   | `#363840`  | `ui::kColorSysIlloNeutralLow`    | `--color-sys-illo-neutral-low`    |
| `desktop/admin/illo/illo-neutral-max`    | `#000000`   | `#ffffff`  | `ui::kColorSysIlloNeutralMax`    | `--color-sys-illo-neutral-max`    |
| `desktop/admin/illo/illo-neutral-mid`    | `#c7c7c7`   | `#4e5059`  | `ui::kColorSysIlloNeutralMid`    | `--color-sys-illo-neutral-mid`    |
| `desktop/admin/illo/illo-neutral-min`    | `#ffffff`   | `#000000`  | `ui::kColorSysIlloNeutralMin`    | `--color-sys-illo-neutral-min`    |
| `desktop/admin/illo/illo-primary-high`   | `#4c8df6`   | `#7cacf8`  | `ui::kColorSysIlloPrimaryHigh`   | `--color-sys-illo-primary-high`   |
| `desktop/admin/illo/illo-primary-low`    | `#a8c7fa`   | `#0b57d0`  | `ui::kColorSysIlloPrimaryLow`    | `--color-sys-illo-primary-low`    |
| `desktop/admin/illo/illo-primary-max`    | `#0b57d0`   | `#a8c7fa`  | `ui::kColorSysIlloPrimaryMax`    | `--color-sys-illo-primary-max`    |
| `desktop/admin/illo/illo-primary-mid`    | `#7cacf8`   | `#1b6ef3`  | `ui::kColorSysIlloPrimaryMid`    | `--color-sys-illo-primary-mid`    |
| `desktop/admin/illo/illo-primary-min`    | `#d3e3fd`   | `#0842a0`  | `ui::kColorSysIlloPrimaryMin`    | `--color-sys-illo-primary-min`    |
| `desktop/admin/illo/illo-secondary-high` | `#3998d3`   | `#5ab3f0`  | `ui::kColorSysIlloSecondaryHigh` | `--color-sys-illo-secondary-high` |
| `desktop/admin/illo/illo-secondary-low`  | `#7fcfff`   | `#00639b`  | `ui::kColorSysIlloSecondaryLow`  | `--color-sys-illo-secondary-low`  |
| `desktop/admin/illo/illo-secondary-max`  | `#00639b`   | `#7fcfff`  | `ui::kColorSysIlloSecondaryMax`  | `--color-sys-illo-secondary-max`  |
| `desktop/admin/illo/illo-secondary-mid`  | `#5ab3f0`   | `#047db7`  | `ui::kColorSysIlloSecondaryMid`  | `--color-sys-illo-secondary-mid`  |
| `desktop/admin/illo/illo-secondary-min`  | `#c2e7ff`   | `#004a77`  | `ui::kColorSysIlloSecondaryMin`  | `--color-sys-illo-secondary-min`  |
| `desktop/admin/illo/illo-tertiary-high`  | `#1ea446`   | `#37be5f`  | `ui::kColorSysIlloTertiaryHigh`  | `--color-sys-illo-tertiary-high`  |
| `desktop/admin/illo/illo-tertiary-low`   | `#6dd58c`   | `#146c2e`  | `ui::kColorSysIlloTertiaryLow`   | `--color-sys-illo-tertiary-low`   |
| `desktop/admin/illo/illo-tertiary-max`   | `#146c2e`   | `#6dd58c`  | `ui::kColorSysIlloTertiaryMax`   | `--color-sys-illo-tertiary-max`   |
| `desktop/admin/illo/illo-tertiary-mid`   | `#37be5f`   | `#198639`  | `ui::kColorSysIlloTertiaryMid`   | `--color-sys-illo-tertiary-mid`   |
| `desktop/admin/illo/illo-tertiary-min`   | `#c4eed0`   | `#0f5223`  | `ui::kColorSysIlloTertiaryMin`   | `--color-sys-illo-tertiary-min`   |

### desktop/admin/ntp

| Figma Variable Name                             | Light Value | Dark Value  | C++ Equivalent Identifier | CSS Equivalent Identifier |
| :---------------------------------------------- | :---------- | :---------- | :------------------------ | :------------------------ |
| `desktop/admin/ntp/blue`                        | `#4285f4`   | `#ffffff`   | `gfx::kGoogleBlue500`     | `--google-blue-500`       |
| `desktop/admin/ntp/green`                       | `#34a853`   | `#ffffff`   | `gfx::kGoogleGreen500`    | `--google-green-500`      |
| `desktop/admin/ntp/input_plate_aim_button_fill` | `#f3f5f6`   | `#f3f5f6`   | **(none)**                | **(none)**                |
| `desktop/admin/ntp/input_plate_aim_button_text` | `#1f1f1f`   | `#1f1f1f`   | **(none)**                | **(none)**                |
| `desktop/admin/ntp/input_plate_fill`            | `#ffffff`   | `#ffffff`   | **(none)**                | **(none)**                |
| `desktop/admin/ntp/input_plate_hover`           | `#1f1f1f0f` | `#1f1f1f0f` | **(none)**                | **(none)**                |
| `desktop/admin/ntp/input_plate_icons`           | `#1f1f1f`   | `#1f1f1f`   | **(none)**                | **(none)**                |
| `desktop/admin/ntp/input_plate_outline`         | `#f0f2f5`   | `#f0f2f5`   | **(none)**                | **(none)**                |
| `desktop/admin/ntp/input_plate_text`            | `#ababab`   | `#ababab`   | **(none)**                | **(none)**                |
| `desktop/admin/ntp/red`                         | `#ea4335`   | `#ffffff`   | `gfx::kGoogleRed500`      | `--google-red-500`        |
| `desktop/admin/ntp/yellow`                      | `#fbbc05`   | `#ffffff`   | `gfx::kGoogleYellow500`   | `--google-yellow-500`     |

### desktop/admin/settings

| Figma Variable Name                          | Light Value | Dark Value | C++ Equivalent Identifier | CSS Equivalent Identifier |
| :------------------------------------------- | :---------- | :--------- | :------------------------ | :------------------------ |
| `desktop/admin/settings/blue-settings-label` | `#1a73e8`   | `#8ab4f8`  | `gfx::kGoogleBlue600`     | `--google-blue-600`       |

### desktop/admin/tab-groups/bookmarks-bar

| Figma Variable Name                             | Light Value | Dark Value | C++ Equivalent Identifier                                             | CSS Equivalent Identifier               |
| :---------------------------------------------- | :---------- | :--------- | :-------------------------------------------------------------------- | :-------------------------------------- |
| `desktop/admin/tab-groups/bookmarks-bar/blue`   | `#e8f0fe`   | `#394354`  | `kColorTabGroupBookmarkBarBlue` / `kColorSavedTabGroupForegroundBlue` | `--color-tab-group-bookmark-bar-blue`   |
| `desktop/admin/tab-groups/bookmarks-bar/cyan`   | `#e4f7fb`   | `#354c51`  | `kColorTabGroupBookmarkBarCyan`                                       | `--color-tab-group-bookmark-bar-cyan`   |
| `desktop/admin/tab-groups/bookmarks-bar/green`  | `#e6f4ea`   | `#37483c`  | `kColorTabGroupBookmarkBarGreen`                                      | `--color-tab-group-bookmark-bar-green`  |
| `desktop/admin/tab-groups/bookmarks-bar/orange` | `#feefe3`   | `#544233`  | `kColorTabGroupBookmarkBarOrange`                                     | `--color-tab-group-bookmark-bar-orange` |
| `desktop/admin/tab-groups/bookmarks-bar/pink`   | `#fde7f3`   | `#553949`  | `kColorTabGroupBookmarkBarPink`                                       | `--color-tab-group-bookmark-bar-pink`   |
| `desktop/admin/tab-groups/bookmarks-bar/purple` | `#f3e8fd`   | `#473954`  | `kColorTabGroupBookmarkBarPurple`                                     | `--color-tab-group-bookmark-bar-purple` |
| `desktop/admin/tab-groups/bookmarks-bar/red`    | `#fce8e6`   | `#523937`  | `kColorTabGroupBookmarkBarRed`                                        | `--color-tab-group-bookmark-bar-red`    |
| `desktop/admin/tab-groups/bookmarks-bar/yellow` | `#fef7e0`   | `#554b30`  | `kColorTabGroupBookmarkBarYellow`                                     | `--color-tab-group-bookmark-bar-yellow` |

### desktop/admin/tab-groups/tab-strip

| Figma Variable Name                         | Light Value | Dark Value | C++ Equivalent Identifier                                                    | CSS Equivalent Identifier                         |
| :------------------------------------------ | :---------- | :--------- | :--------------------------------------------------------------------------- | :------------------------------------------------ |
| `desktop/admin/tab-groups/tab-strip/blue`   | `#1a73e8`   | `#8ab4f8`  | `kColorTabGroupTabStripFrameActiveBlue` / `kColorSavedTabGroupOutlineBlue`   | `--color-tab-group-tab-strip-frame-active-blue`   |
| `desktop/admin/tab-groups/tab-strip/blue 2` | `#1a73e8`   | `#8ab4f8`  | **(none)**                                                                   | **(none)**                                        |
| `desktop/admin/tab-groups/tab-strip/blue 3` | `#1a73e8`   | `#8ab4f8`  | **(none)**                                                                   | **(none)**                                        |
| `desktop/admin/tab-groups/tab-strip/blue 4` | `#1a73e8`   | `#8ab4f8`  | **(none)**                                                                   | **(none)**                                        |
| `desktop/admin/tab-groups/tab-strip/blue 5` | `#1a73e8`   | `#8ab4f8`  | **(none)**                                                                   | **(none)**                                        |
| `desktop/admin/tab-groups/tab-strip/cyan`   | `#007b83`   | `#78d9ec`  | `kColorTabGroupTabStripFrameActiveCyan`                                      | `--color-tab-group-tab-strip-frame-active-cyan`   |
| `desktop/admin/tab-groups/tab-strip/green`  | `#188038`   | `#81c995`  | `kColorTabGroupTabStripFrameActiveGreen` / `kColorSavedTabGroupOutlineGreen` | `--color-tab-group-tab-strip-frame-active-green`  |
| `desktop/admin/tab-groups/tab-strip/orange` | `#e8710a`   | `#fcad70`  | `kColorTabGroupTabStripFrameActiveOrange`                                    | `--color-tab-group-tab-strip-frame-active-orange` |
| `desktop/admin/tab-groups/tab-strip/pink`   | `#d01884`   | `#ff8bcb`  | `kColorTabGroupTabStripFrameActivePink`                                      | `--color-tab-group-tab-strip-frame-active-pink`   |
| `desktop/admin/tab-groups/tab-strip/purple` | `#a142f4`   | `#c58af9`  | `kColorTabGroupTabStripFrameActivePurple`                                    | `--color-tab-group-tab-strip-frame-active-purple` |
| `desktop/admin/tab-groups/tab-strip/red`    | `#d93025`   | `#f28b82`  | `kColorTabGroupTabStripFrameActiveRed`                                       | `--color-tab-group-tab-strip-frame-active-red`    |
| `desktop/admin/tab-groups/tab-strip/yellow` | `#f9ab00`   | `#fdd663`  | `kColorTabGroupTabStripFrameActiveYellow`                                    | `--color-tab-group-tab-strip-frame-active-yellow` |

______________________________________________________________________

## 2. Chrome typography

Variables from the `🖥️ Chrome typography` collection (`ChromeOS` mode).

### desktop/font

| Figma Variable Name     | Light Value        | Dark Value | C++ Equivalent Identifier | CSS Equivalent Identifier |
| :---------------------- | :----------------- | :--------- | :------------------------ | :------------------------ |
| `desktop/font/body`     | `Google Sans Text` | —          | **(none)**                | **(none)**                |
| `desktop/font/headline` | `Google Sans`      | —          | **(none)**                | **(none)**                |

### desktop/font_weight

| Figma Variable Name           | Light Value | Dark Value | C++ Equivalent Identifier   | CSS Equivalent Identifier |
| :---------------------------- | :---------- | :--------- | :-------------------------- | :------------------------ |
| `desktop/font_weight/bold`    | `Bold`      | —          | `gfx::Font::Weight::BOLD`   | **(none)**                |
| `desktop/font_weight/medium`  | `Medium`    | —          | `gfx::Font::Weight::MEDIUM` | **(none)**                |
| `desktop/font_weight/regular` | `Regular`   | —          | `gfx::Font::Weight::NORMAL` | **(none)**                |

### desktop/font_size

| Figma Variable Name                         | Light Value | Dark Value | C++ Equivalent Identifier | CSS Equivalent Identifier |
| :------------------------------------------ | :---------- | :--------- | :------------------------ | :------------------------ |
| `desktop/font_size/body-five`               | `11`        | —          | **(none)**                | **(none)**                |
| `desktop/font_size/body-four`               | `12`        | —          | **(none)**                | **(none)**                |
| `desktop/font_size/body-one`                | `16`        | —          | **(none)**                | **(none)**                |
| `desktop/font_size/body-three`              | `13`        | —          | **(none)**                | **(none)**                |
| `desktop/font_size/body-two`                | `14`        | —          | **(none)**                | **(none)**                |
| `desktop/font_size/button`                  | `13`        | —          | **(none)**                | **(none)**                |
| `desktop/font_size/caption`                 | `9`         | —          | **(none)**                | **(none)**                |
| `desktop/font_size/headline-five`           | `14`        | —          | **(none)**                | **(none)**                |
| `desktop/font_size/headline-four`           | `16`        | —          | **(none)**                | **(none)**                |
| `desktop/font_size/headline-one`            | `24`        | —          | **(none)**                | **(none)**                |
| `desktop/font_size/headline-three`          | `18`        | —          | **(none)**                | **(none)**                |
| `desktop/font_size/headline-three-settings` | `15`        | —          | **(none)**                | **(none)**                |
| `desktop/font_size/headline-title-settings` | `22`        | —          | **(none)**                | **(none)**                |
| `desktop/font_size/headline-two`            | `20`        | —          | **(none)**                | **(none)**                |
| `desktop/font_size/label`                   | `9`         | —          | **(none)**                | **(none)**                |

### desktop/line_height

| Figma Variable Name                           | Light Value | Dark Value | C++ Equivalent Identifier | CSS Equivalent Identifier |
| :-------------------------------------------- | :---------- | :--------- | :------------------------ | :------------------------ |
| `desktop/line_height/body-five`               | `16`        | —          | **(none)**                | **(none)**                |
| `desktop/line_height/body-four`               | `18`        | —          | **(none)**                | **(none)**                |
| `desktop/line_height/body-one`                | `24`        | —          | **(none)**                | **(none)**                |
| `desktop/line_height/body-three`              | `20`        | —          | **(none)**                | **(none)**                |
| `desktop/line_height/body-two`                | `20`        | —          | **(none)**                | **(none)**                |
| `desktop/line_height/button`                  | `20`        | —          | **(none)**                | **(none)**                |
| `desktop/line_height/caption`                 | `12`        | —          | **(none)**                | **(none)**                |
| `desktop/line_height/headline-five`           | `20`        | —          | **(none)**                | **(none)**                |
| `desktop/line_height/headline-four`           | `24`        | —          | **(none)**                | **(none)**                |
| `desktop/line_height/headline-one`            | `32`        | —          | **(none)**                | **(none)**                |
| `desktop/line_height/headline-three`          | `24`        | —          | **(none)**                | **(none)**                |
| `desktop/line_height/headline-three-settings` | `22`        | —          | **(none)**                | **(none)**                |
| `desktop/line_height/headline-title-settings` | `22`        | —          | **(none)**                | **(none)**                |
| `desktop/line_height/headline-two`            | `24`        | —          | **(none)**                | **(none)**                |
| `desktop/line_height/label`                   | `9`         | —          | **(none)**                | **(none)**                |

______________________________________________________________________

## 3. Shape

Variables from the `Shape` collection.

### desktop/corner-radius

| Figma Variable Name                   | Light Value | Dark Value | C++ Equivalent Identifier                                    | CSS Equivalent Identifier |
| :------------------------------------ | :---------- | :--------- | :----------------------------------------------------------- | :------------------------ |
| `desktop/corner-radius/2`             | `2`         | —          | **(none)**                                                   | **(none)**                |
| `desktop/corner-radius/3`             | `3`         | —          | **(none)**                                                   | **(none)**                |
| `desktop/corner-radius/4`             | `4`         | —          | `views::ShapeSysTokens::kXSmall` / `views::Emphasis::kLow`   | **(none)**                |
| `desktop/corner-radius/5`             | `5`         | —          | **(none)**                                                   | **(none)**                |
| `desktop/corner-radius/6`             | `6`         | —          | **(none)**                                                   | **(none)**                |
| `desktop/corner-radius/8`             | `8`         | —          | `views::ShapeSysTokens::kSmall` / `views::Emphasis::kHigh`   | `--cr-card-border-radius` |
| `desktop/corner-radius/10`            | `10`        | —          | **(none)**                                                   | **(none)**                |
| `desktop/corner-radius/12`            | `12`        | —          | `views::ShapeSysTokens::kMediumSmall`                        | **(none)**                |
| `desktop/corner-radius/16`            | `16`        | —          | `views::ShapeSysTokens::kMedium`                             | **(none)**                |
| `desktop/corner-radius/20`            | `20`        | —          | **(none)**                                                   | **(none)**                |
| `desktop/corner-radius/24`            | `24`        | —          | `views::ShapeSysTokens::kLarge`                              | **(none)**                |
| `desktop/corner-radius/fully-rounded` | `999`       | —          | `views::ShapeSysTokens::kFull` / `views::Emphasis::kMaximum` | **(none)**                |

### desktop/spacing

| Figma Variable Name  | Light Value | Dark Value | C++ Equivalent Identifier | CSS Equivalent Identifier        |
| :------------------- | :---------- | :--------- | :------------------------ | :------------------------------- |
| `desktop/spacing/2`  | `2`         | —          | **(none)**                | **(none)**                       |
| `desktop/spacing/3`  | `3`         | —          | **(none)**                | **(none)**                       |
| `desktop/spacing/4`  | `4`         | —          | **(none)**                | **(none)**                       |
| `desktop/spacing/5`  | `5`         | —          | **(none)**                | **(none)**                       |
| `desktop/spacing/6`  | `6`         | —          | **(none)**                | **(none)**                       |
| `desktop/spacing/7`  | `7`         | —          | **(none)**                | **(none)**                       |
| `desktop/spacing/8`  | `8`         | —          | **(none)**                | **(none)**                       |
| `desktop/spacing/9`  | `9`         | —          | **(none)**                | **(none)**                       |
| `desktop/spacing/10` | `10`        | —          | **(none)**                | **(none)**                       |
| `desktop/spacing/11` | `11`        | —          | **(none)**                | **(none)**                       |
| `desktop/spacing/12` | `12`        | —          | **(none)**                | `--cr-button-edge-spacing`       |
| `desktop/spacing/13` | `13`        | —          | **(none)**                | **(none)**                       |
| `desktop/spacing/14` | `14`        | —          | **(none)**                | **(none)**                       |
| `desktop/spacing/15` | `15`        | —          | **(none)**                | **(none)**                       |
| `desktop/spacing/16` | `16`        | —          | **(none)**                | `--cr-form-field-bottom-spacing` |
| `desktop/spacing/18` | `18`        | —          | **(none)**                | **(none)**                       |
| `desktop/spacing/20` | `20`        | —          | **(none)**                | `--cr-section-padding`           |
| `desktop/spacing/22` | `22`        | —          | **(none)**                | **(none)**                       |
| `desktop/spacing/24` | `24`        | —          | **(none)**                | `--cr-controlled-by-spacing`     |
| `desktop/spacing/28` | `28`        | —          | **(none)**                | **(none)**                       |
| `desktop/spacing/32` | `32`        | —          | **(none)**                | **(none)**                       |
| `desktop/spacing/48` | `48`        | —          | **(none)**                | **(none)**                       |

______________________________________________________________________

## 4. Elevation

Variables from the `Elevation` collection, grouped by elevation level.

### desktop/elevation/1/elevation/1

| Figma Variable Name                              | Light Value | Dark Value | C++ Equivalent Identifier | CSS Equivalent Identifier |
| :----------------------------------------------- | :---------- | :--------- | :------------------------ | :------------------------ |
| `desktop/elevation/1/elevation/1/ambient/Blur`   | `3`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/1/ambient/Color`  | `#00000026` | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/1/ambient/Spread` | `1`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/1/ambient/X`      | `0`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/1/ambient/Y`      | `1`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/1/key/Blur`       | `2`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/1/key/Color`      | `#0000004d` | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/1/key/Spread`     | `0`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/1/key/X`          | `0`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/1/key/Y`          | `1`         | —          | **(none)**                | **(none)**                |

### desktop/elevation/1/elevation/2

| Figma Variable Name                              | Light Value | Dark Value | C++ Equivalent Identifier | CSS Equivalent Identifier |
| :----------------------------------------------- | :---------- | :--------- | :------------------------ | :------------------------ |
| `desktop/elevation/1/elevation/2/ambient/Blur`   | `6`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/2/ambient/Color`  | `#00000026` | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/2/ambient/Spread` | `2`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/2/ambient/X`      | `0`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/2/ambient/Y`      | `2`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/2/key/Blur`       | `2`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/2/key/Color`      | `#0000004d` | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/2/key/Spread`     | `0`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/2/key/X`          | `0`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/2/key/Y`          | `1`         | —          | **(none)**                | **(none)**                |

### desktop/elevation/1/elevation/3

| Figma Variable Name                              | Light Value | Dark Value | C++ Equivalent Identifier | CSS Equivalent Identifier |
| :----------------------------------------------- | :---------- | :--------- | :------------------------ | :------------------------ |
| `desktop/elevation/1/elevation/3/ambient/Blur`   | `3`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/3/ambient/Color`  | `#0000004d` | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/3/ambient/Spread` | `0`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/3/ambient/X`      | `0`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/3/ambient/Y`      | `1`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/3/key/Blur`       | `8`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/3/key/Color`      | `#00000026` | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/3/key/Spread`     | `3`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/3/key/X`          | `0`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/3/key/Y`          | `4`         | —          | **(none)**                | **(none)**                |

### desktop/elevation/1/elevation/4

| Figma Variable Name                              | Light Value | Dark Value | C++ Equivalent Identifier | CSS Equivalent Identifier |
| :----------------------------------------------- | :---------- | :--------- | :------------------------ | :------------------------ |
| `desktop/elevation/1/elevation/4/ambient/Blur`   | `3`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/4/ambient/Color`  | `#0000004d` | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/4/ambient/Spread` | `0`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/4/ambient/X`      | `0`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/4/ambient/Y`      | `2`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/4/key/Blur`       | `10`        | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/4/key/Color`      | `#00000026` | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/4/key/Spread`     | `4`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/4/key/X`          | `0`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/4/key/Y`          | `6`         | —          | **(none)**                | **(none)**                |

### desktop/elevation/1/elevation/5

| Figma Variable Name                              | Light Value | Dark Value | C++ Equivalent Identifier | CSS Equivalent Identifier |
| :----------------------------------------------- | :---------- | :--------- | :------------------------ | :------------------------ |
| `desktop/elevation/1/elevation/5/ambient/Blur`   | `4`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/5/ambient/Color`  | `#0000004d` | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/5/ambient/Spread` | `0`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/5/ambient/X`      | `0`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/5/ambient/Y`      | `4`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/5/key/Blur`       | `12`        | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/5/key/Color`      | `#00000026` | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/5/key/Spread`     | `6`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/5/key/X`          | `0`         | —          | **(none)**                | **(none)**                |
| `desktop/elevation/1/elevation/5/key/Y`          | `8`         | —          | **(none)**                | **(none)**                |

______________________________________________________________________

## 5. Styles

Composite Figma styles (27 text styles, 5 effect styles, 2 paint styles) that
build on the variables above.

### Text Styles

| Figma Variable Name               | Light Value                      | Dark Value | C++ Equivalent Identifier                                          | CSS Equivalent Identifier |
| :-------------------------------- | :------------------------------- | :--------- | :----------------------------------------------------------------- | :------------------------ |
| `desktop/body/caption (bold)`     | `Google Sans Text Bold 9/12`     | —          | `views::style::STYLE_CAPTION_BOLD`                                 | **(none)**                |
| `desktop/body/caption (medium)`   | `Google Sans Text Medium 9/12`   | —          | `views::style::STYLE_CAPTION_MEDIUM`                               | **(none)**                |
| `desktop/body/caption (regular)`  | `Google Sans Text Regular 9/12`  | —          | `views::style::STYLE_CAPTION`                                      | **(none)**                |
| `desktop/body/five (bold)`        | `Google Sans Text Bold 11/16`    | —          | `views::style::STYLE_BODY_5_BOLD`                                  | **(none)**                |
| `desktop/body/five (medium)`      | `Google Sans Text Medium 11/16`  | —          | `views::style::STYLE_BODY_5_MEDIUM`                                | **(none)**                |
| `desktop/body/five (regular)`     | `Google Sans Text Regular 11/16` | —          | `views::style::STYLE_BODY_5`                                       | **(none)**                |
| `desktop/body/four (bold)`        | `Google Sans Text Bold 12/18`    | —          | `views::style::STYLE_BODY_4_BOLD`                                  | **(none)**                |
| `desktop/body/four (medium)`      | `Google Sans Text Medium 12/18`  | —          | `views::style::STYLE_BODY_4_MEDIUM`                                | **(none)**                |
| `desktop/body/four (regular)`     | `Google Sans Text Regular 12/18` | —          | `views::style::STYLE_BODY_4`                                       | **(none)**                |
| `desktop/body/one (bold)`         | `Google Sans Text Bold 16/24`    | —          | `views::style::STYLE_BODY_1_BOLD`                                  | **(none)**                |
| `desktop/body/one (medium)`       | `Google Sans Text Medium 16/24`  | —          | `views::style::STYLE_BODY_1_MEDIUM`                                | **(none)**                |
| `desktop/body/one (regular)`      | `Google Sans Text Regular 16/24` | —          | `views::style::STYLE_BODY_1`                                       | **(none)**                |
| `desktop/body/three (bold)`       | `Google Sans Text Bold 13/20`    | —          | `views::style::STYLE_BODY_3_BOLD`                                  | **(none)**                |
| `desktop/body/three (medium)`     | `Google Sans Text Medium 13/20`  | —          | `views::style::STYLE_BODY_3_MEDIUM`                                | **(none)**                |
| `desktop/body/three (regular)`    | `Google Sans Text Regular 13/20` | —          | `views::style::STYLE_BODY_3`                                       | **(none)**                |
| `desktop/body/two (bold)`         | `Google Sans Text Bold 14/20`    | —          | `views::style::STYLE_BODY_2_BOLD`                                  | **(none)**                |
| `desktop/body/two (medium)`       | `Google Sans Text Medium 14/20`  | —          | `views::style::STYLE_BODY_2_MEDIUM`                                | **(none)**                |
| `desktop/body/two (regular)`      | `Google Sans Text Regular 14/20` | —          | `views::style::STYLE_BODY_2`                                       | **(none)**                |
| `desktop/headline/five`           | `Google Sans Medium 14/20`       | —          | `views::style::STYLE_HEADLINE_5`                                   | **(none)**                |
| `desktop/headline/four`           | `Google Sans Medium 16/24`       | —          | `views::style::STYLE_HEADLINE_4`                                   | **(none)**                |
| `desktop/headline/one`            | `Google Sans Medium 24/32`       | —          | `views::style::STYLE_HEADLINE_1`                                   | **(none)**                |
| `desktop/headline/three`          | `Google Sans Medium 18/24`       | —          | `views::style::STYLE_HEADLINE_3`                                   | **(none)**                |
| `desktop/headline/three-settings` | `Google Sans Text Medium 15/22`  | —          | **(none)**                                                         | **(none)**                |
| `desktop/headline/title-settings` | `Google Sans Medium 22/22`       | —          | **(none)**                                                         | **(none)**                |
| `desktop/headline/two`            | `Google Sans Medium 20/24`       | —          | `views::style::STYLE_HEADLINE_2`                                   | **(none)**                |
| `desktop/special/button`          | `Google Sans Text Medium 13/20`  | —          | `views::style::CONTEXT_BUTTON_MD`                                  | **(none)**                |
| `desktop/special/label`           | `Google Sans Text Bold 9/9`      | —          | `views::style::STYLE_CAPTION_BOLD` / `views::style::CONTEXT_BADGE` | **(none)**                |

### Effect Styles

| Figma Variable Name   | Light Value                                             | Dark Value | C++ Equivalent Identifier                                                                                                      | CSS Equivalent Identifier |
| :-------------------- | :------------------------------------------------------ | :--------- | :----------------------------------------------------------------------------------------------------------------------------- | :------------------------ |
| `desktop/elevation/1` | `#00000026 0px 1px 3px 1px; #0000004d 0px 1px 2px 0px`  | —          | **(none)**                                                                                                                     | `--cr-elevation-1`        |
| `desktop/elevation/2` | `#00000026 0px 2px 6px 2px; #0000004d 0px 1px 2px 0px`  | —          | **(none)**                                                                                                                     | `--cr-elevation-2`        |
| `desktop/elevation/3` | `#0000004d 0px 1px 3px 0px; #00000026 0px 4px 8px 3px`  | —          | `views::Emphasis::kHigh` / `ui::kColorShadowValueKeyShadowElevationThree` / `ui::kColorShadowValueAmbientShadowElevationThree` | `--cr-elevation-3`        |
| `desktop/elevation/4` | `#0000004d 0px 2px 3px 0px; #00000026 0px 6px 10px 4px` | —          | `ui::kColorShadowValueKeyShadowElevationFour` / `ui::kColorShadowValueAmbientShadowElevationFour`                              | `--cr-elevation-4`        |
| `desktop/elevation/5` | `#0000004d 0px 4px 4px 0px; #00000026 0px 8px 12px 6px` | —          | **(none)**                                                                                                                     | `--cr-elevation-5`        |

### Paint Styles

| Figma Variable Name                     | Light Value                                     | Dark Value | C++ Equivalent Identifier | CSS Equivalent Identifier |
| :-------------------------------------- | :---------------------------------------------- | :--------- | :------------------------ | :------------------------ |
| `desktop/admin/yellow` (paint style)    | `#ffdea6`                                       | —          | **(none)**                | **(none)**                |
| `desktop/gen_AI/gradient` (paint style) | `GRADIENT_LINEAR(#d3e3fdff@0%, #e7f8edff@100%)` | —          | **(none)**                | **(none)**                |

______________________________________________________________________

## Token Resolution Pipelines

```mermaid
flowchart TD
    FigmaToken["Figma Design Token<br/>(e.g., sys/primary-colors/primary)"]

    subgraph ViewsDesktop ["C++ Views (Desktop)"]
        ColorId["ui::ColorId<br/>(e.g., ui::kColorButtonBackgroundProminent)"]
        ColorProvider["ui::ColorProvider::GetColor()"]
    end

    subgraph WebUIDesktop ["WebUI (Desktop)"]
        CSSVar["CSS Custom Property<br/>(e.g., --color-button-background-prominent)"]
        CSSToken["--color-sys-* token stylesheet"]
    end

    FigmaToken --> ColorId --> ColorProvider
    FigmaToken --> CSSVar --> CSSToken
```
