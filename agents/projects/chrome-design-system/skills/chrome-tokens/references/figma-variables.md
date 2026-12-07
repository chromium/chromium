# CDDS Design Kit - Core UI (Chrome) - Variable Definitions

This document catalogs all **396 Chrome Desktop design tokens** defined in the
[**CDDS Design Kit — Core UI (Chrome)**](https://www.figma.com/design/qj3RvxSvSMVdw4tcH8GVMX/CDDS-Design-Kit---Core-UI--Chrome-)
Figma file (file key `qj3RvxSvSMVdw4tcH8GVMX`): **362 `desktop/*` variables**,
plus **27 text styles**, **5 effect styles**, and **2 paint styles** that build
on them. The five `desktop/ref/neutral-surface/*` variables are skipped for now.

The variables are organized into Figma collections and variable path groups for
easy reference and implementation across Chromium WebUI and C++ Views. See
[tokens.md](./tokens.md) for their C++, CSS, and Clank equivalents and for dark
mode values.

> [!NOTE] Synced from the live Figma file on 2026-12-03. Scope is limited to
> Chrome Desktop (`desktop/*`) tokens. The file's Gemini tokens (`gem/*`,
> `gemini/*`) are intentionally excluded. `desktop/ref/secondary/secondary-12`
> is `#ffffff` in Figma, which looks like a Figma error (Chromium uses
> `#002238`).

- **Color values** are from the `baseline/light` mode of the `🎨 Colors`
  collection, with aliases resolved. The collection also has `baseline/dark`,
  `themed/green/*`, and `themed/purple/*` modes.
- **Typography values** are from the `ChromeOS` mode of the
  `🖥️ Chrome typography` collection. Only font families and the medium weight
  differ by platform:

| Variable Name                | ChromeOS           | ChromeOS Legacy | Windows    | Mac           |
| :--------------------------- | :----------------- | :-------------- | :--------- | :------------ |
| `desktop/font/headline`      | `Google Sans`      | `Roboto`        | `Segoe UI` | `SF Pro Text` |
| `desktop/font/body`          | `Google Sans Text` | `Roboto`        | `Segoe UI` | `SF Pro Text` |
| `desktop/font_weight/medium` | `Medium`           | `Medium`        | `Semibold` | `Medium`      |

## Summary Table of Contents

- [1. Colors](#1-colors) (`243` entries)
  - [desktop/sys/base-colors](#desktopsysbase-colors) (`6`)
  - [desktop/sys/component-colors](#desktopsyscomponent-colors) (`8`)
  - [desktop/sys/container-colors](#desktopsyscontainer-colors) (`3`)
  - [desktop/sys/doNotUse](#desktopsysdonotuse) (`3`)
  - [desktop/sys/error-colors](#desktopsyserror-colors) (`4`)
  - [desktop/sys/mode string](#desktopsysmode-string) (`1`)
  - [desktop/sys/outline-colors](#desktopsysoutline-colors) (`3`)
  - [desktop/sys/primary-colors](#desktopsysprimary-colors) (`3`)
  - [desktop/sys/secondary-colors](#desktopsyssecondary-colors) (`2`)
  - [desktop/sys/state-colors](#desktopsysstate-colors) (`17`)
  - [desktop/sys/static-colors](#desktopsysstatic-colors) (`2`)
  - [desktop/sys/surface-colors](#desktopsyssurface-colors) (`16`)
  - [desktop/sys/tertiary-colors](#desktopsystertiary-colors) (`5`)
  - [desktop/ref/error](#desktopreferror) (`13`)
  - [desktop/ref/neutral](#desktoprefneutral) (`19`)
  - [desktop/ref/neutral-variant](#desktoprefneutral-variant) (`15`)
  - [desktop/ref/primary](#desktoprefprimary) (`13`)
  - [desktop/ref/secondary](#desktoprefsecondary) (`17`)
  - [desktop/ref/tertiary](#desktopreftertiary) (`13`)
  - [desktop/ref/transparencies](#desktopreftransparencies) (`23`)
  - [desktop/admin/bubble](#desktopadminbubble) (`1`)
  - [desktop/admin/g](#desktopadming) (`4`)
  - [desktop/admin/illo](#desktopadminillo) (`20`)
  - [desktop/admin/ntp](#desktopadminntp) (`11`)
  - [desktop/admin/settings](#desktopadminsettings) (`1`)
  - [desktop/admin/tab-groups/bookmarks-bar](#desktopadmintab-groupsbookmarks-bar)
    (`8`)
  - [desktop/admin/tab-groups/tab-strip](#desktopadmintab-groupstab-strip)
    (`12`)
- [2. Chrome typography](#2-chrome-typography) (`35` entries)
  - [desktop/font](#desktopfont) (`2`)
  - [desktop/font_weight](#desktopfontweight) (`3`)
  - [desktop/font_size](#desktopfontsize) (`15`)
  - [desktop/line_height](#desktoplineheight) (`15`)
- [3. Shape](#3-shape) (`34` entries)
  - [desktop/corner-radius](#desktopcorner-radius) (`12`)
  - [desktop/spacing](#desktopspacing) (`22`)
- [4. Elevation](#4-elevation) (`50` entries)
  - [desktop/elevation/1/elevation/1](#desktopelevation1elevation1) (`10`)
  - [desktop/elevation/1/elevation/2](#desktopelevation1elevation2) (`10`)
  - [desktop/elevation/1/elevation/3](#desktopelevation1elevation3) (`10`)
  - [desktop/elevation/1/elevation/4](#desktopelevation1elevation4) (`10`)
  - [desktop/elevation/1/elevation/5](#desktopelevation1elevation5) (`10`)
- [5. Styles](#5-styles) (`34` entries)
  - [Text Styles](#text-styles) (`27`)
  - [Effect Styles](#effect-styles) (`5`)
  - [Paint Styles](#paint-styles) (`2`)

______________________________________________________________________

## 1. Colors

Variables from the `🎨 Colors` collection (243 active variables; the 5
`desktop/ref/neutral-surface/*` variables are skipped for now).

### desktop/sys/base-colors

| Variable Name                                     | Value / Definition | Preview   |
| :------------------------------------------------ | :----------------- | :-------- |
| `desktop/sys/base-colors/base`                    | `#ffffff`          | `#ffffff` |
| `desktop/sys/base-colors/base-container`          | `#edf2fa`          | `#edf2fa` |
| `desktop/sys/base-colors/base-container-elevated` | `#ffffff`          | `#ffffff` |
| `desktop/sys/base-colors/base-container-nav`      | `#edf2fa`          | `#edf2fa` |
| `desktop/sys/base-colors/base-tonal-container`    | `#d3e3fd`          | `#d3e3fd` |
| `desktop/sys/base-colors/on-base-tonal-container` | `#041e49`          | `#041e49` |

### desktop/sys/component-colors

| Variable Name                                              | Value / Definition | Preview   |
| :--------------------------------------------------------- | :----------------- | :-------- |
| `desktop/sys/component-colors/divider`                     | `#d3e3fd`          | `#d3e3fd` |
| `desktop/sys/component-colors/header`                      | `#d3e3fd`          | `#d3e3fd` |
| `desktop/sys/component-colors/header-container`            | `#ecf3fe`          | `#ecf3fe` |
| `desktop/sys/component-colors/omnibox-container`           | `#edf2fa`          | `#edf2fa` |
| `desktop/sys/component-colors/on-header-divider`           | `#a8c7fa`          | `#a8c7fa` |
| `desktop/sys/component-colors/on-header-primary`           | `#0b57d0`          | `#0b57d0` |
| `desktop/sys/component-colors/side-navigation-icon-active` | `#0b57d0`          | `#0b57d0` |
| `desktop/sys/component-colors/side-navigation-text-active` | `#0b57d0`          | `#0b57d0` |

### desktop/sys/container-colors

| Variable Name                                     | Value / Definition | Preview   |
| :------------------------------------------------ | :----------------- | :-------- |
| `desktop/sys/container-colors/neutral-container`  | `#f2f2f2`          | `#f2f2f2` |
| `desktop/sys/container-colors/on-tonal-container` | `#041e49`          | `#041e49` |
| `desktop/sys/container-colors/tonal-container`    | `#d3e3fd`          | `#d3e3fd` |

### desktop/sys/doNotUse

| Variable Name                               | Value / Definition | Preview   |
| :------------------------------------------ | :----------------- | :-------- |
| `desktop/sys/doNotUse/on-surface-secondary` | `#474747`          | `#474747` |
| `desktop/sys/doNotUse/on-surface-variant`   | `#444746`          | `#444746` |
| `desktop/sys/doNotUse/surface-variant`      | `#e1e3e1`          | `#e1e3e1` |

### desktop/sys/error-colors

| Variable Name                                 | Value / Definition | Preview   |
| :-------------------------------------------- | :----------------- | :-------- |
| `desktop/sys/error-colors/error`              | `#b3261e`          | `#b3261e` |
| `desktop/sys/error-colors/error-container`    | `#f9dedc`          | `#f9dedc` |
| `desktop/sys/error-colors/on-error`           | `#ffffff`          | `#ffffff` |
| `desktop/sys/error-colors/on-error-container` | `#410e0b`          | `#410e0b` |

### desktop/sys/mode string

| Variable Name                  | Value / Definition | Preview |
| :----------------------------- | :----------------- | :------ |
| `desktop/sys/mode string/mode` | `Light`            | `Light` |

### desktop/sys/outline-colors

| Variable Name                                | Value / Definition | Preview   |
| :------------------------------------------- | :----------------- | :-------- |
| `desktop/sys/outline-colors/neutral-outline` | `#c7c7c7`          | `#c7c7c7` |
| `desktop/sys/outline-colors/outline`         | `#747775`          | `#747775` |
| `desktop/sys/outline-colors/tonal-outline`   | `#a8c7fa`          | `#a8c7fa` |

### desktop/sys/primary-colors

| Variable Name                                 | Value / Definition | Preview   |
| :-------------------------------------------- | :----------------- | :-------- |
| `desktop/sys/primary-colors/gradient-primary` | `#d3e3fd`          | `#d3e3fd` |
| `desktop/sys/primary-colors/on-primary`       | `#ffffff`          | `#ffffff` |
| `desktop/sys/primary-colors/primary`          | `#0b57d0`          | `#0b57d0` |

### desktop/sys/secondary-colors

| Variable Name                               | Value / Definition | Preview   |
| :------------------------------------------ | :----------------- | :-------- |
| `desktop/sys/secondary-colors/on-secondary` | `#ffffff`          | `#ffffff` |
| `desktop/sys/secondary-colors/secondary`    | `#00639b`          | `#00639b` |

### desktop/sys/state-colors

| Variable Name                                                  | Value / Definition | Preview     |
| :------------------------------------------------------------- | :----------------- | :---------- |
| `desktop/sys/state-colors/state-disabled`                      | `#1f1f1f61`        | `#1f1f1f61` |
| `desktop/sys/state-colors/state-disabled-container`            | `#1f1f1f1f`        | `#1f1f1f1f` |
| `desktop/sys/state-colors/state-focus-highlight`               | `#1f1f1f0f`        | `#1f1f1f0f` |
| `desktop/sys/state-colors/state-focus-ring`                    | `#0b57d0`          | `#0b57d0`   |
| `desktop/sys/state-colors/state-header-hover`                  | `#a8c7fa`          | `#a8c7fa`   |
| `desktop/sys/state-colors/state-hover-bright-blend-protection` | `#1f1f1f0f`        | `#1f1f1f0f` |
| `desktop/sys/state-colors/state-hover-dim-blend-protection`    | `#062e6f2e`        | `#062e6f2e` |
| `desktop/sys/state-colors/state-hover-on-prominent`            | `#fdfcfb1a`        | `#fdfcfb1a` |
| `desktop/sys/state-colors/state-hover-on-subtle`               | `#1f1f1f0f`        | `#1f1f1f0f` |
| `desktop/sys/state-colors/state-inactive-ring`                 | `#062e6f8c`        | `#062e6f8c` |
| `desktop/sys/state-colors/state-on-header-hover`               | `#062e6f`          | `#062e6f`   |
| `desktop/sys/state-colors/state-on-text-highlight`             | `#ffffff`          | `#ffffff`   |
| `desktop/sys/state-colors/state-ripple-neutral-on-prominent`   | `#fdfcfb29`        | `#fdfcfb29` |
| `desktop/sys/state-colors/state-ripple-neutral-on-subtle`      | `#1f1f1f14`        | `#1f1f1f14` |
| `desktop/sys/state-colors/state-ripple-primary`                | `#7cacf852`        | `#7cacf852` |
| `desktop/sys/state-colors/state-scrim`                         | `#00000099`        | `#00000099` |
| `desktop/sys/state-colors/state-text-highlight`                | `#0b57d0`          | `#0b57d0`   |

### desktop/sys/static-colors

| Variable Name                     | Value / Definition | Preview   |
| :-------------------------------- | :----------------- | :-------- |
| `desktop/sys/static-colors/black` | `#000000`          | `#000000` |
| `desktop/sys/static-colors/white` | `#ffffff`          | `#ffffff` |

### desktop/sys/surface-colors

| Variable Name                                        | Value / Definition | Preview     |
| :--------------------------------------------------- | :----------------- | :---------- |
| `desktop/sys/surface-colors/inverse-on-surface`      | `#f2f2f2`          | `#f2f2f2`   |
| `desktop/sys/surface-colors/inverse-primary`         | `#a8c7fa`          | `#a8c7fa`   |
| `desktop/sys/surface-colors/inverse-surface`         | `#303030`          | `#303030`   |
| `desktop/sys/surface-colors/inverse-surface-primary` | `#062e6f`          | `#062e6f`   |
| `desktop/sys/surface-colors/on-surface`              | `#1f1f1f`          | `#1f1f1f`   |
| `desktop/sys/surface-colors/on-surface-primary`      | `#041e49`          | `#041e49`   |
| `desktop/sys/surface-colors/on-surface-subtle`       | `#474747`          | `#474747`   |
| `desktop/sys/surface-colors/shadow`                  | `#000000`          | `#000000`   |
| `desktop/sys/surface-colors/surface`                 | `#ffffff`          | `#ffffff`   |
| `desktop/sys/surface-colors/surface-1`               | `#f8fafd`          | `#f8fafd`   |
| `desktop/sys/surface-colors/surface-2`               | `#f3f6fc`          | `#f3f6fc`   |
| `desktop/sys/surface-colors/surface-3`               | `#eff3fa`          | `#eff3fa`   |
| `desktop/sys/surface-colors/surface-4`               | `#edf2fa`          | `#edf2fa`   |
| `desktop/sys/surface-colors/surface-5`               | `#eaf0f9`          | `#eaf0f9`   |
| `desktop/sys/surface-colors/surface-transparent`     | `#ffffff00`        | `#ffffff00` |
| `desktop/sys/surface-colors/surface-variant`         | `#e1e3e1`          | `#e1e3e1`   |

### desktop/sys/tertiary-colors

| Variable Name                                       | Value / Definition | Preview   |
| :-------------------------------------------------- | :----------------- | :-------- |
| `desktop/sys/tertiary-colors/gradient-tertiary`     | `#e7f8ed`          | `#e7f8ed` |
| `desktop/sys/tertiary-colors/on-tertiary`           | `#ffffff`          | `#ffffff` |
| `desktop/sys/tertiary-colors/on-tertiary-container` | `#072711`          | `#072711` |
| `desktop/sys/tertiary-colors/tertiary`              | `#146c2e`          | `#146c2e` |
| `desktop/sys/tertiary-colors/tertiary-container`    | `#c4eed0`          | `#c4eed0` |

### desktop/ref/error

| Variable Name                 | Value / Definition | Preview   |
| :---------------------------- | :----------------- | :-------- |
| `desktop/ref/error/error-0`   | `#000000`          | `#000000` |
| `desktop/ref/error/error-10`  | `#410e0b`          | `#410e0b` |
| `desktop/ref/error/error-20`  | `#601410`          | `#601410` |
| `desktop/ref/error/error-30`  | `#8c1d18`          | `#8c1d18` |
| `desktop/ref/error/error-40`  | `#b3261e`          | `#b3261e` |
| `desktop/ref/error/error-50`  | `#dc362e`          | `#dc362e` |
| `desktop/ref/error/error-60`  | `#e46962`          | `#e46962` |
| `desktop/ref/error/error-70`  | `#ec928e`          | `#ec928e` |
| `desktop/ref/error/error-80`  | `#f2b8b5`          | `#f2b8b5` |
| `desktop/ref/error/error-90`  | `#f9dedc`          | `#f9dedc` |
| `desktop/ref/error/error-95`  | `#fceeee`          | `#fceeee` |
| `desktop/ref/error/error-99`  | `#fffbf9`          | `#fffbf9` |
| `desktop/ref/error/error-100` | `#ffffff`          | `#ffffff` |

### desktop/ref/neutral

| Variable Name                     | Value / Definition | Preview   |
| :-------------------------------- | :----------------- | :-------- |
| `desktop/ref/neutral/neutral-0`   | `#000000`          | `#000000` |
| `desktop/ref/neutral/neutral-10`  | `#1f1f1f`          | `#1f1f1f` |
| `desktop/ref/neutral/neutral-11`  | `#1c1c14`          | `#1c1c14` |
| `desktop/ref/neutral/neutral-12`  | `#1f2020`          | `#1f2020` |
| `desktop/ref/neutral/neutral-15`  | `#282828`          | `#282828` |
| `desktop/ref/neutral/neutral-20`  | `#303030`          | `#303030` |
| `desktop/ref/neutral/neutral-25`  | `#3c3c3c`          | `#3c3c3c` |
| `desktop/ref/neutral/neutral-30`  | `#474747`          | `#474747` |
| `desktop/ref/neutral/neutral-40`  | `#5e5e5e`          | `#5e5e5e` |
| `desktop/ref/neutral/neutral-50`  | `#757575`          | `#757575` |
| `desktop/ref/neutral/neutral-60`  | `#8f8f8f`          | `#8f8f8f` |
| `desktop/ref/neutral/neutral-70`  | `#ababab`          | `#ababab` |
| `desktop/ref/neutral/neutral-80`  | `#c7c7c7`          | `#c7c7c7` |
| `desktop/ref/neutral/neutral-90`  | `#e3e3e3`          | `#e3e3e3` |
| `desktop/ref/neutral/neutral-94`  | `#efeded`          | `#efeded` |
| `desktop/ref/neutral/neutral-95`  | `#f2f2f2`          | `#f2f2f2` |
| `desktop/ref/neutral/neutral-98`  | `#faf9f8`          | `#faf9f8` |
| `desktop/ref/neutral/neutral-99`  | `#fdfcfb`          | `#fdfcfb` |
| `desktop/ref/neutral/neutral-100` | `#ffffff`          | `#ffffff` |

### desktop/ref/neutral-variant

| Variable Name                                     | Value / Definition | Preview   |
| :------------------------------------------------ | :----------------- | :-------- |
| `desktop/ref/neutral-variant/neutral-variant-0`   | `#000000`          | `#000000` |
| `desktop/ref/neutral-variant/neutral-variant-10`  | `#191d1c`          | `#191d1c` |
| `desktop/ref/neutral-variant/neutral-variant-15`  | `#232726`          | `#232726` |
| `desktop/ref/neutral-variant/neutral-variant-20`  | `#2d312f`          | `#2d312f` |
| `desktop/ref/neutral-variant/neutral-variant-30`  | `#444746`          | `#444746` |
| `desktop/ref/neutral-variant/neutral-variant-40`  | `#5c5f5e`          | `#5c5f5e` |
| `desktop/ref/neutral-variant/neutral-variant-50`  | `#747775`          | `#747775` |
| `desktop/ref/neutral-variant/neutral-variant-60`  | `#8e918f`          | `#8e918f` |
| `desktop/ref/neutral-variant/neutral-variant-70`  | `#a9acaa`          | `#a9acaa` |
| `desktop/ref/neutral-variant/neutral-variant-80`  | `#c4c7c5`          | `#c4c7c5` |
| `desktop/ref/neutral-variant/neutral-variant-90`  | `#e1e3e1`          | `#e1e3e1` |
| `desktop/ref/neutral-variant/neutral-variant-94`  | `#e5e3d6`          | `#e5e3d6` |
| `desktop/ref/neutral-variant/neutral-variant-95`  | `#eff2ef`          | `#eff2ef` |
| `desktop/ref/neutral-variant/neutral-variant-99`  | `#fafdfb`          | `#fafdfb` |
| `desktop/ref/neutral-variant/neutral-variant-100` | `#ffffff`          | `#ffffff` |

### desktop/ref/primary

| Variable Name                     | Value / Definition | Preview   |
| :-------------------------------- | :----------------- | :-------- |
| `desktop/ref/primary/primary-0`   | `#000000`          | `#000000` |
| `desktop/ref/primary/primary-10`  | `#041e49`          | `#041e49` |
| `desktop/ref/primary/primary-20`  | `#062e6f`          | `#062e6f` |
| `desktop/ref/primary/primary-30`  | `#0842a0`          | `#0842a0` |
| `desktop/ref/primary/primary-40`  | `#0b57d0`          | `#0b57d0` |
| `desktop/ref/primary/primary-50`  | `#1b6ef3`          | `#1b6ef3` |
| `desktop/ref/primary/primary-60`  | `#4c8df6`          | `#4c8df6` |
| `desktop/ref/primary/primary-70`  | `#7cacf8`          | `#7cacf8` |
| `desktop/ref/primary/primary-80`  | `#a8c7fa`          | `#a8c7fa` |
| `desktop/ref/primary/primary-90`  | `#d3e3fd`          | `#d3e3fd` |
| `desktop/ref/primary/primary-95`  | `#ecf3fe`          | `#ecf3fe` |
| `desktop/ref/primary/primary-99`  | `#fafbff`          | `#fafbff` |
| `desktop/ref/primary/primary-100` | `#ffffff`          | `#ffffff` |

### desktop/ref/secondary

| Variable Name                         | Value / Definition | Preview   |
| :------------------------------------ | :----------------- | :-------- |
| `desktop/ref/secondary/secondary-0`   | `#000000`          | `#000000` |
| `desktop/ref/secondary/secondary-10`  | `#001d35`          | `#001d35` |
| `desktop/ref/secondary/secondary-12`  | `#ffffff`          | `#ffffff` |
| `desktop/ref/secondary/secondary-15`  | `#002845`          | `#002845` |
| `desktop/ref/secondary/secondary-20`  | `#003355`          | `#003355` |
| `desktop/ref/secondary/secondary-25`  | `#003f66`          | `#003f66` |
| `desktop/ref/secondary/secondary-30`  | `#004a77`          | `#004a77` |
| `desktop/ref/secondary/secondary-35`  | `#005789`          | `#005789` |
| `desktop/ref/secondary/secondary-40`  | `#00639b`          | `#00639b` |
| `desktop/ref/secondary/secondary-50`  | `#047db7`          | `#047db7` |
| `desktop/ref/secondary/secondary-60`  | `#3998d3`          | `#3998d3` |
| `desktop/ref/secondary/secondary-70`  | `#5ab3f0`          | `#5ab3f0` |
| `desktop/ref/secondary/secondary-80`  | `#7fcfff`          | `#7fcfff` |
| `desktop/ref/secondary/secondary-90`  | `#c2e7ff`          | `#c2e7ff` |
| `desktop/ref/secondary/secondary-95`  | `#dff3ff`          | `#dff3ff` |
| `desktop/ref/secondary/secondary-99`  | `#f7fcff`          | `#f7fcff` |
| `desktop/ref/secondary/secondary-100` | `#ffffff`          | `#ffffff` |

### desktop/ref/tertiary

| Variable Name                       | Value / Definition | Preview   |
| :---------------------------------- | :----------------- | :-------- |
| `desktop/ref/tertiary/tertiary-0`   | `#000000`          | `#000000` |
| `desktop/ref/tertiary/tertiary-10`  | `#072711`          | `#072711` |
| `desktop/ref/tertiary/tertiary-20`  | `#0a3818`          | `#0a3818` |
| `desktop/ref/tertiary/tertiary-30`  | `#0f5223`          | `#0f5223` |
| `desktop/ref/tertiary/tertiary-40`  | `#146c2e`          | `#146c2e` |
| `desktop/ref/tertiary/tertiary-50`  | `#198639`          | `#198639` |
| `desktop/ref/tertiary/tertiary-60`  | `#1ea446`          | `#1ea446` |
| `desktop/ref/tertiary/tertiary-70`  | `#37be5f`          | `#37be5f` |
| `desktop/ref/tertiary/tertiary-80`  | `#6dd58c`          | `#6dd58c` |
| `desktop/ref/tertiary/tertiary-90`  | `#c4eed0`          | `#c4eed0` |
| `desktop/ref/tertiary/tertiary-95`  | `#e7f8ed`          | `#e7f8ed` |
| `desktop/ref/tertiary/tertiary-99`  | `#f2ffee`          | `#f2ffee` |
| `desktop/ref/tertiary/tertiary-100` | `#ffffff`          | `#ffffff` |

### desktop/ref/transparencies

| Variable Name                                       | Value / Definition | Preview     |
| :-------------------------------------------------- | :----------------- | :---------- |
| `desktop/ref/transparencies/neutra-10-38%`          | `#1f1f1f61`        | `#1f1f1f61` |
| `desktop/ref/transparencies/neutral-10-0%`          | `#1f1f1f00`        | `#1f1f1f00` |
| `desktop/ref/transparencies/neutral-10-6%`          | `#1f1f1f0f`        | `#1f1f1f0f` |
| `desktop/ref/transparencies/neutral-10-8%`          | `#1f1f1f14`        | `#1f1f1f14` |
| `desktop/ref/transparencies/neutral-10-12%`         | `#1f1f1f1f`        | `#1f1f1f1f` |
| `desktop/ref/transparencies/neutral-11-6%`          | `#1c1c140f`        | `#1c1c140f` |
| `desktop/ref/transparencies/neutral-11-8%`          | `#1c1c1414`        | `#1c1c1414` |
| `desktop/ref/transparencies/neutral-11-12%`         | `#1c1c141f`        | `#1c1c141f` |
| `desktop/ref/transparencies/neutral-70-55%`         | `#ababab8c`        | `#ababab8c` |
| `desktop/ref/transparencies/neutral-99-0%`          | `#fdfcfb00`        | `#fdfcfb00` |
| `desktop/ref/transparencies/neutral-99-10%`         | `#fdfcfb1a`        | `#fdfcfb1a` |
| `desktop/ref/transparencies/neutral-99-16%`         | `#fdfcfb29`        | `#fdfcfb29` |
| `desktop/ref/transparencies/neutral-100-0%`         | `#ffffff00`        | `#ffffff00` |
| `desktop/ref/transparencies/neutral-variant-94-12%` | `#e5e3d61f`        | `#e5e3d61f` |
| `desktop/ref/transparencies/neutral-variant-94-38%` | `#e5e3d661`        | `#e5e3d661` |
| `desktop/ref/transparencies/primary-0-60%`          | `#00000099`        | `#00000099` |
| `desktop/ref/transparencies/primary-20-18%`         | `#062e6f2e`        | `#062e6f2e` |
| `desktop/ref/transparencies/primary-20-55%`         | `#062e6f8c`        | `#062e6f8c` |
| `desktop/ref/transparencies/primary-60-32%`         | `#4c8df652`        | `#4c8df652` |
| `desktop/ref/transparencies/primary-70-32%`         | `#7cacf852`        | `#7cacf852` |
| `desktop/ref/transparencies/primary-70-55%`         | `#7cacf88c`        | `#7cacf88c` |
| `desktop/ref/transparencies/primary-90-12%`         | `#e3e3e31f`        | `#e3e3e31f` |
| `desktop/ref/transparencies/primary-90-38%`         | `#e3e3e361`        | `#e3e3e361` |

### desktop/admin/bubble

| Variable Name                          | Value / Definition | Preview   |
| :------------------------------------- | :----------------- | :-------- |
| `desktop/admin/bubble/google_tranlate` | `#5f6369`          | `#5f6369` |

### desktop/admin/g

| Variable Name            | Value / Definition | Preview   |
| :----------------------- | :----------------- | :-------- |
| `desktop/admin/g/blue`   | `#4285f4`          | `#4285f4` |
| `desktop/admin/g/green`  | `#34a853`          | `#34a853` |
| `desktop/admin/g/red`    | `#ea4335`          | `#ea4335` |
| `desktop/admin/g/yellow` | `#fbbc05`          | `#fbbc05` |

### desktop/admin/illo

| Variable Name                            | Value / Definition | Preview   |
| :--------------------------------------- | :----------------- | :-------- |
| `desktop/admin/illo/illo-neutral-high`   | `#757575`          | `#757575` |
| `desktop/admin/illo/illo-neutral-low`    | `#e3e3e3`          | `#e3e3e3` |
| `desktop/admin/illo/illo-neutral-max`    | `#000000`          | `#000000` |
| `desktop/admin/illo/illo-neutral-mid`    | `#c7c7c7`          | `#c7c7c7` |
| `desktop/admin/illo/illo-neutral-min`    | `#ffffff`          | `#ffffff` |
| `desktop/admin/illo/illo-primary-high`   | `#4c8df6`          | `#4c8df6` |
| `desktop/admin/illo/illo-primary-low`    | `#a8c7fa`          | `#a8c7fa` |
| `desktop/admin/illo/illo-primary-max`    | `#0b57d0`          | `#0b57d0` |
| `desktop/admin/illo/illo-primary-mid`    | `#7cacf8`          | `#7cacf8` |
| `desktop/admin/illo/illo-primary-min`    | `#d3e3fd`          | `#d3e3fd` |
| `desktop/admin/illo/illo-secondary-high` | `#3998d3`          | `#3998d3` |
| `desktop/admin/illo/illo-secondary-low`  | `#7fcfff`          | `#7fcfff` |
| `desktop/admin/illo/illo-secondary-max`  | `#00639b`          | `#00639b` |
| `desktop/admin/illo/illo-secondary-mid`  | `#5ab3f0`          | `#5ab3f0` |
| `desktop/admin/illo/illo-secondary-min`  | `#c2e7ff`          | `#c2e7ff` |
| `desktop/admin/illo/illo-tertiary-high`  | `#1ea446`          | `#1ea446` |
| `desktop/admin/illo/illo-tertiary-low`   | `#6dd58c`          | `#6dd58c` |
| `desktop/admin/illo/illo-tertiary-max`   | `#146c2e`          | `#146c2e` |
| `desktop/admin/illo/illo-tertiary-mid`   | `#37be5f`          | `#37be5f` |
| `desktop/admin/illo/illo-tertiary-min`   | `#c4eed0`          | `#c4eed0` |

### desktop/admin/ntp

| Variable Name                                   | Value / Definition | Preview     |
| :---------------------------------------------- | :----------------- | :---------- |
| `desktop/admin/ntp/blue`                        | `#4285f4`          | `#4285f4`   |
| `desktop/admin/ntp/green`                       | `#34a853`          | `#34a853`   |
| `desktop/admin/ntp/input_plate_aim_button_fill` | `#f3f5f6`          | `#f3f5f6`   |
| `desktop/admin/ntp/input_plate_aim_button_text` | `#1f1f1f`          | `#1f1f1f`   |
| `desktop/admin/ntp/input_plate_fill`            | `#ffffff`          | `#ffffff`   |
| `desktop/admin/ntp/input_plate_hover`           | `#1f1f1f0f`        | `#1f1f1f0f` |
| `desktop/admin/ntp/input_plate_icons`           | `#1f1f1f`          | `#1f1f1f`   |
| `desktop/admin/ntp/input_plate_outline`         | `#f0f2f5`          | `#f0f2f5`   |
| `desktop/admin/ntp/input_plate_text`            | `#ababab`          | `#ababab`   |
| `desktop/admin/ntp/red`                         | `#ea4335`          | `#ea4335`   |
| `desktop/admin/ntp/yellow`                      | `#fbbc05`          | `#fbbc05`   |

### desktop/admin/settings

| Variable Name                                | Value / Definition | Preview   |
| :------------------------------------------- | :----------------- | :-------- |
| `desktop/admin/settings/blue-settings-label` | `#1a73e8`          | `#1a73e8` |

### desktop/admin/tab-groups/bookmarks-bar

| Variable Name                                   | Value / Definition | Preview   |
| :---------------------------------------------- | :----------------- | :-------- |
| `desktop/admin/tab-groups/bookmarks-bar/blue`   | `#e8f0fe`          | `#e8f0fe` |
| `desktop/admin/tab-groups/bookmarks-bar/cyan`   | `#e4f7fb`          | `#e4f7fb` |
| `desktop/admin/tab-groups/bookmarks-bar/green`  | `#e6f4ea`          | `#e6f4ea` |
| `desktop/admin/tab-groups/bookmarks-bar/orange` | `#feefe3`          | `#feefe3` |
| `desktop/admin/tab-groups/bookmarks-bar/pink`   | `#fde7f3`          | `#fde7f3` |
| `desktop/admin/tab-groups/bookmarks-bar/purple` | `#f3e8fd`          | `#f3e8fd` |
| `desktop/admin/tab-groups/bookmarks-bar/red`    | `#fce8e6`          | `#fce8e6` |
| `desktop/admin/tab-groups/bookmarks-bar/yellow` | `#fef7e0`          | `#fef7e0` |

### desktop/admin/tab-groups/tab-strip

| Variable Name                               | Value / Definition | Preview   |
| :------------------------------------------ | :----------------- | :-------- |
| `desktop/admin/tab-groups/tab-strip/blue`   | `#1a73e8`          | `#1a73e8` |
| `desktop/admin/tab-groups/tab-strip/blue 2` | `#1a73e8`          | `#1a73e8` |
| `desktop/admin/tab-groups/tab-strip/blue 3` | `#1a73e8`          | `#1a73e8` |
| `desktop/admin/tab-groups/tab-strip/blue 4` | `#1a73e8`          | `#1a73e8` |
| `desktop/admin/tab-groups/tab-strip/blue 5` | `#1a73e8`          | `#1a73e8` |
| `desktop/admin/tab-groups/tab-strip/cyan`   | `#007b83`          | `#007b83` |
| `desktop/admin/tab-groups/tab-strip/green`  | `#188038`          | `#188038` |
| `desktop/admin/tab-groups/tab-strip/orange` | `#e8710a`          | `#e8710a` |
| `desktop/admin/tab-groups/tab-strip/pink`   | `#d01884`          | `#d01884` |
| `desktop/admin/tab-groups/tab-strip/purple` | `#a142f4`          | `#a142f4` |
| `desktop/admin/tab-groups/tab-strip/red`    | `#d93025`          | `#d93025` |
| `desktop/admin/tab-groups/tab-strip/yellow` | `#f9ab00`          | `#f9ab00` |

## 2. Chrome typography

Variables from the `🖥️ Chrome typography` collection (`ChromeOS` mode).

### desktop/font

| Variable Name           | Value / Definition | Preview            |
| :---------------------- | :----------------- | :----------------- |
| `desktop/font/body`     | `Google Sans Text` | `Google Sans Text` |
| `desktop/font/headline` | `Google Sans`      | `Google Sans`      |

### desktop/font_weight

| Variable Name                 | Value / Definition | Preview   |
| :---------------------------- | :----------------- | :-------- |
| `desktop/font_weight/bold`    | `Bold`             | `Bold`    |
| `desktop/font_weight/medium`  | `Medium`           | `Medium`  |
| `desktop/font_weight/regular` | `Regular`          | `Regular` |

### desktop/font_size

| Variable Name                               | Value / Definition | Preview |
| :------------------------------------------ | :----------------- | :------ |
| `desktop/font_size/body-five`               | `11`               | `11`    |
| `desktop/font_size/body-four`               | `12`               | `12`    |
| `desktop/font_size/body-one`                | `16`               | `16`    |
| `desktop/font_size/body-three`              | `13`               | `13`    |
| `desktop/font_size/body-two`                | `14`               | `14`    |
| `desktop/font_size/button`                  | `13`               | `13`    |
| `desktop/font_size/caption`                 | `9`                | `9`     |
| `desktop/font_size/headline-five`           | `14`               | `14`    |
| `desktop/font_size/headline-four`           | `16`               | `16`    |
| `desktop/font_size/headline-one`            | `24`               | `24`    |
| `desktop/font_size/headline-three`          | `18`               | `18`    |
| `desktop/font_size/headline-three-settings` | `15`               | `15`    |
| `desktop/font_size/headline-title-settings` | `22`               | `22`    |
| `desktop/font_size/headline-two`            | `20`               | `20`    |
| `desktop/font_size/label`                   | `9`                | `9`     |

### desktop/line_height

| Variable Name                                 | Value / Definition | Preview |
| :-------------------------------------------- | :----------------- | :------ |
| `desktop/line_height/body-five`               | `16`               | `16`    |
| `desktop/line_height/body-four`               | `18`               | `18`    |
| `desktop/line_height/body-one`                | `24`               | `24`    |
| `desktop/line_height/body-three`              | `20`               | `20`    |
| `desktop/line_height/body-two`                | `20`               | `20`    |
| `desktop/line_height/button`                  | `20`               | `20`    |
| `desktop/line_height/caption`                 | `12`               | `12`    |
| `desktop/line_height/headline-five`           | `20`               | `20`    |
| `desktop/line_height/headline-four`           | `24`               | `24`    |
| `desktop/line_height/headline-one`            | `32`               | `32`    |
| `desktop/line_height/headline-three`          | `24`               | `24`    |
| `desktop/line_height/headline-three-settings` | `22`               | `22`    |
| `desktop/line_height/headline-title-settings` | `22`               | `22`    |
| `desktop/line_height/headline-two`            | `24`               | `24`    |
| `desktop/line_height/label`                   | `9`                | `9`     |

## 3. Shape

Variables from the `Shape` collection.

### desktop/corner-radius

| Variable Name                         | Value / Definition | Preview |
| :------------------------------------ | :----------------- | :------ |
| `desktop/corner-radius/2`             | `2`                | `2`     |
| `desktop/corner-radius/3`             | `3`                | `3`     |
| `desktop/corner-radius/4`             | `4`                | `4`     |
| `desktop/corner-radius/5`             | `5`                | `5`     |
| `desktop/corner-radius/6`             | `6`                | `6`     |
| `desktop/corner-radius/8`             | `8`                | `8`     |
| `desktop/corner-radius/10`            | `10`               | `10`    |
| `desktop/corner-radius/12`            | `12`               | `12`    |
| `desktop/corner-radius/16`            | `16`               | `16`    |
| `desktop/corner-radius/20`            | `20`               | `20`    |
| `desktop/corner-radius/24`            | `24`               | `24`    |
| `desktop/corner-radius/fully-rounded` | `999`              | `999`   |

### desktop/spacing

| Variable Name        | Value / Definition | Preview |
| :------------------- | :----------------- | :------ |
| `desktop/spacing/2`  | `2`                | `2`     |
| `desktop/spacing/3`  | `3`                | `3`     |
| `desktop/spacing/4`  | `4`                | `4`     |
| `desktop/spacing/5`  | `5`                | `5`     |
| `desktop/spacing/6`  | `6`                | `6`     |
| `desktop/spacing/7`  | `7`                | `7`     |
| `desktop/spacing/8`  | `8`                | `8`     |
| `desktop/spacing/9`  | `9`                | `9`     |
| `desktop/spacing/10` | `10`               | `10`    |
| `desktop/spacing/11` | `11`               | `11`    |
| `desktop/spacing/12` | `12`               | `12`    |
| `desktop/spacing/13` | `13`               | `13`    |
| `desktop/spacing/14` | `14`               | `14`    |
| `desktop/spacing/15` | `15`               | `15`    |
| `desktop/spacing/16` | `16`               | `16`    |
| `desktop/spacing/18` | `18`               | `18`    |
| `desktop/spacing/20` | `20`               | `20`    |
| `desktop/spacing/22` | `22`               | `22`    |
| `desktop/spacing/24` | `24`               | `24`    |
| `desktop/spacing/28` | `28`               | `28`    |
| `desktop/spacing/32` | `32`               | `32`    |
| `desktop/spacing/48` | `48`               | `48`    |

## 4. Elevation

Variables from the `Elevation` collection, grouped by elevation level.

### desktop/elevation/1/elevation/1

| Variable Name                                    | Value / Definition | Preview     |
| :----------------------------------------------- | :----------------- | :---------- |
| `desktop/elevation/1/elevation/1/ambient/Blur`   | `3`                | `3`         |
| `desktop/elevation/1/elevation/1/ambient/Color`  | `#00000026`        | `#00000026` |
| `desktop/elevation/1/elevation/1/ambient/Spread` | `1`                | `1`         |
| `desktop/elevation/1/elevation/1/ambient/X`      | `0`                | `0`         |
| `desktop/elevation/1/elevation/1/ambient/Y`      | `1`                | `1`         |
| `desktop/elevation/1/elevation/1/key/Blur`       | `2`                | `2`         |
| `desktop/elevation/1/elevation/1/key/Color`      | `#0000004d`        | `#0000004d` |
| `desktop/elevation/1/elevation/1/key/Spread`     | `0`                | `0`         |
| `desktop/elevation/1/elevation/1/key/X`          | `0`                | `0`         |
| `desktop/elevation/1/elevation/1/key/Y`          | `1`                | `1`         |

### desktop/elevation/1/elevation/2

| Variable Name                                    | Value / Definition | Preview     |
| :----------------------------------------------- | :----------------- | :---------- |
| `desktop/elevation/1/elevation/2/ambient/Blur`   | `6`                | `6`         |
| `desktop/elevation/1/elevation/2/ambient/Color`  | `#00000026`        | `#00000026` |
| `desktop/elevation/1/elevation/2/ambient/Spread` | `2`                | `2`         |
| `desktop/elevation/1/elevation/2/ambient/X`      | `0`                | `0`         |
| `desktop/elevation/1/elevation/2/ambient/Y`      | `2`                | `2`         |
| `desktop/elevation/1/elevation/2/key/Blur`       | `2`                | `2`         |
| `desktop/elevation/1/elevation/2/key/Color`      | `#0000004d`        | `#0000004d` |
| `desktop/elevation/1/elevation/2/key/Spread`     | `0`                | `0`         |
| `desktop/elevation/1/elevation/2/key/X`          | `0`                | `0`         |
| `desktop/elevation/1/elevation/2/key/Y`          | `1`                | `1`         |

### desktop/elevation/1/elevation/3

| Variable Name                                    | Value / Definition | Preview     |
| :----------------------------------------------- | :----------------- | :---------- |
| `desktop/elevation/1/elevation/3/ambient/Blur`   | `3`                | `3`         |
| `desktop/elevation/1/elevation/3/ambient/Color`  | `#0000004d`        | `#0000004d` |
| `desktop/elevation/1/elevation/3/ambient/Spread` | `0`                | `0`         |
| `desktop/elevation/1/elevation/3/ambient/X`      | `0`                | `0`         |
| `desktop/elevation/1/elevation/3/ambient/Y`      | `1`                | `1`         |
| `desktop/elevation/1/elevation/3/key/Blur`       | `8`                | `8`         |
| `desktop/elevation/1/elevation/3/key/Color`      | `#00000026`        | `#00000026` |
| `desktop/elevation/1/elevation/3/key/Spread`     | `3`                | `3`         |
| `desktop/elevation/1/elevation/3/key/X`          | `0`                | `0`         |
| `desktop/elevation/1/elevation/3/key/Y`          | `4`                | `4`         |

### desktop/elevation/1/elevation/4

| Variable Name                                    | Value / Definition | Preview     |
| :----------------------------------------------- | :----------------- | :---------- |
| `desktop/elevation/1/elevation/4/ambient/Blur`   | `3`                | `3`         |
| `desktop/elevation/1/elevation/4/ambient/Color`  | `#0000004d`        | `#0000004d` |
| `desktop/elevation/1/elevation/4/ambient/Spread` | `0`                | `0`         |
| `desktop/elevation/1/elevation/4/ambient/X`      | `0`                | `0`         |
| `desktop/elevation/1/elevation/4/ambient/Y`      | `2`                | `2`         |
| `desktop/elevation/1/elevation/4/key/Blur`       | `10`               | `10`        |
| `desktop/elevation/1/elevation/4/key/Color`      | `#00000026`        | `#00000026` |
| `desktop/elevation/1/elevation/4/key/Spread`     | `4`                | `4`         |
| `desktop/elevation/1/elevation/4/key/X`          | `0`                | `0`         |
| `desktop/elevation/1/elevation/4/key/Y`          | `6`                | `6`         |

### desktop/elevation/1/elevation/5

| Variable Name                                    | Value / Definition | Preview     |
| :----------------------------------------------- | :----------------- | :---------- |
| `desktop/elevation/1/elevation/5/ambient/Blur`   | `4`                | `4`         |
| `desktop/elevation/1/elevation/5/ambient/Color`  | `#0000004d`        | `#0000004d` |
| `desktop/elevation/1/elevation/5/ambient/Spread` | `0`                | `0`         |
| `desktop/elevation/1/elevation/5/ambient/X`      | `0`                | `0`         |
| `desktop/elevation/1/elevation/5/ambient/Y`      | `4`                | `4`         |
| `desktop/elevation/1/elevation/5/key/Blur`       | `12`               | `12`        |
| `desktop/elevation/1/elevation/5/key/Color`      | `#00000026`        | `#00000026` |
| `desktop/elevation/1/elevation/5/key/Spread`     | `6`                | `6`         |
| `desktop/elevation/1/elevation/5/key/X`          | `0`                | `0`         |
| `desktop/elevation/1/elevation/5/key/Y`          | `8`                | `8`         |

> [!NOTE] In Figma, the elevation variables are nested as
> `desktop/elevation/1/elevation/<level>/...`. The `desktop/elevation/3` effect
> style still binds the older `desktop/elevation/3/{key,ambient}/*` variable
> names, which are not local variables in this file; its resolved values match
> the `desktop/elevation/1/elevation/3/*` variables.

## 5. Styles

Composite Figma styles (27 text styles, 5 effect styles, 2 paint styles) that
build on the variables above.

### Text Styles

| Variable Name                     | Value / Definition                                                                                                                                                                                                  | Preview                          |
| :-------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | :------------------------------- |
| `desktop/body/caption (bold)`     | `Font(family: "desktop/font/body", style: desktop/font_weight/bold, size: desktop/font_size/caption, weight: 700, lineHeight: desktop/line_height/caption, letterSpacing: 0)`                                       | `Google Sans Text Bold 9/12`     |
| `desktop/body/caption (medium)`   | `Font(family: "desktop/font/body", style: desktop/font_weight/medium, size: desktop/font_size/caption, weight: 500, lineHeight: desktop/line_height/caption, letterSpacing: 0)`                                     | `Google Sans Text Medium 9/12`   |
| `desktop/body/caption (regular)`  | `Font(family: "desktop/font/body", style: desktop/font_weight/regular, size: desktop/font_size/caption, weight: 400, lineHeight: desktop/line_height/caption, letterSpacing: 0)`                                    | `Google Sans Text Regular 9/12`  |
| `desktop/body/five (bold)`        | `Font(family: "desktop/font/body", style: desktop/font_weight/bold, size: desktop/font_size/body-five, weight: 700, lineHeight: desktop/line_height/body-five, letterSpacing: 0)`                                   | `Google Sans Text Bold 11/16`    |
| `desktop/body/five (medium)`      | `Font(family: "desktop/font/body", style: desktop/font_weight/medium, size: desktop/font_size/body-five, weight: 500, lineHeight: desktop/line_height/body-five, letterSpacing: 0)`                                 | `Google Sans Text Medium 11/16`  |
| `desktop/body/five (regular)`     | `Font(family: "desktop/font/body", style: desktop/font_weight/regular, size: desktop/font_size/body-five, weight: 400, lineHeight: desktop/line_height/body-five, letterSpacing: 0)`                                | `Google Sans Text Regular 11/16` |
| `desktop/body/four (bold)`        | `Font(family: "desktop/font/body", style: desktop/font_weight/bold, size: desktop/font_size/body-four, weight: 700, lineHeight: desktop/line_height/body-four, letterSpacing: 0)`                                   | `Google Sans Text Bold 12/18`    |
| `desktop/body/four (medium)`      | `Font(family: "desktop/font/body", style: desktop/font_weight/medium, size: desktop/font_size/body-four, weight: 500, lineHeight: desktop/line_height/body-four, letterSpacing: 0)`                                 | `Google Sans Text Medium 12/18`  |
| `desktop/body/four (regular)`     | `Font(family: "desktop/font/body", style: desktop/font_weight/regular, size: desktop/font_size/body-four, weight: 400, lineHeight: desktop/line_height/body-four, letterSpacing: 0)`                                | `Google Sans Text Regular 12/18` |
| `desktop/body/one (bold)`         | `Font(family: "desktop/font/body", style: desktop/font_weight/bold, size: desktop/font_size/body-one, weight: 700, lineHeight: desktop/line_height/body-one, letterSpacing: 0)`                                     | `Google Sans Text Bold 16/24`    |
| `desktop/body/one (medium)`       | `Font(family: "desktop/font/body", style: desktop/font_weight/medium, size: desktop/font_size/body-one, weight: 500, lineHeight: desktop/line_height/body-one, letterSpacing: 0)`                                   | `Google Sans Text Medium 16/24`  |
| `desktop/body/one (regular)`      | `Font(family: "desktop/font/body", style: desktop/font_weight/regular, size: desktop/font_size/body-one, weight: 400, lineHeight: desktop/line_height/body-one, letterSpacing: 0)`                                  | `Google Sans Text Regular 16/24` |
| `desktop/body/three (bold)`       | `Font(family: "desktop/font/body", style: desktop/font_weight/bold, size: desktop/font_size/body-three, weight: 700, lineHeight: desktop/line_height/body-three, letterSpacing: 0)`                                 | `Google Sans Text Bold 13/20`    |
| `desktop/body/three (medium)`     | `Font(family: "desktop/font/body", style: desktop/font_weight/medium, size: desktop/font_size/body-three, weight: 500, lineHeight: desktop/line_height/body-three, letterSpacing: 0)`                               | `Google Sans Text Medium 13/20`  |
| `desktop/body/three (regular)`    | `Font(family: "desktop/font/body", style: desktop/font_weight/regular, size: desktop/font_size/body-three, weight: 400, lineHeight: desktop/line_height/body-three, letterSpacing: 0)`                              | `Google Sans Text Regular 13/20` |
| `desktop/body/two (bold)`         | `Font(family: "desktop/font/body", style: desktop/font_weight/bold, size: desktop/font_size/body-two, weight: 700, lineHeight: desktop/line_height/body-two, letterSpacing: 0)`                                     | `Google Sans Text Bold 14/20`    |
| `desktop/body/two (medium)`       | `Font(family: "desktop/font/body", style: desktop/font_weight/medium, size: desktop/font_size/body-two, weight: 500, lineHeight: desktop/line_height/body-two, letterSpacing: 0)`                                   | `Google Sans Text Medium 14/20`  |
| `desktop/body/two (regular)`      | `Font(family: "desktop/font/body", style: desktop/font_weight/regular, size: desktop/font_size/body-two, weight: 400, lineHeight: desktop/line_height/body-two, letterSpacing: 0)`                                  | `Google Sans Text Regular 14/20` |
| `desktop/headline/five`           | `Font(family: "desktop/font/headline", style: desktop/font_weight/medium, size: desktop/font_size/headline-five, weight: 500, lineHeight: desktop/line_height/headline-five, letterSpacing: 0)`                     | `Google Sans Medium 14/20`       |
| `desktop/headline/four`           | `Font(family: "desktop/font/headline", style: desktop/font_weight/medium, size: desktop/font_size/headline-four, weight: 500, lineHeight: desktop/line_height/headline-four, letterSpacing: 0)`                     | `Google Sans Medium 16/24`       |
| `desktop/headline/one`            | `Font(family: "desktop/font/headline", style: desktop/font_weight/medium, size: desktop/font_size/headline-one, weight: 500, lineHeight: desktop/line_height/headline-one, letterSpacing: 0)`                       | `Google Sans Medium 24/32`       |
| `desktop/headline/three`          | `Font(family: "desktop/font/headline", style: desktop/font_weight/medium, size: desktop/font_size/headline-three, weight: 500, lineHeight: desktop/line_height/headline-three, letterSpacing: 0)`                   | `Google Sans Medium 18/24`       |
| `desktop/headline/three-settings` | `Font(family: "desktop/font/body", style: desktop/font_weight/medium, size: desktop/font_size/headline-three-settings, weight: 500, lineHeight: desktop/line_height/headline-three-settings, letterSpacing: 0)`     | `Google Sans Text Medium 15/22`  |
| `desktop/headline/title-settings` | `Font(family: "desktop/font/headline", style: desktop/font_weight/medium, size: desktop/font_size/headline-title-settings, weight: 500, lineHeight: desktop/line_height/headline-title-settings, letterSpacing: 0)` | `Google Sans Medium 22/22`       |
| `desktop/headline/two`            | `Font(family: "desktop/font/headline", style: desktop/font_weight/medium, size: desktop/font_size/headline-two, weight: 500, lineHeight: desktop/line_height/headline-two, letterSpacing: 0)`                       | `Google Sans Medium 20/24`       |
| `desktop/special/button`          | `Font(family: "desktop/font/body", style: desktop/font_weight/medium, size: desktop/font_size/button, weight: 500, lineHeight: desktop/line_height/button, letterSpacing: 0)`                                       | `Google Sans Text Medium 13/20`  |
| `desktop/special/label`           | `Font(family: "desktop/font/body", style: desktop/font_weight/bold, size: desktop/font_size/label, weight: 700, lineHeight: desktop/line_height/label, letterSpacing: 0)`                                           | `Google Sans Text Bold 9/9`      |

### Effect Styles

| Variable Name         | Value / Definition                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     | Preview                                                 |
| :-------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------ |
| `desktop/elevation/1` | `Effect(type: DROP_SHADOW, color: #00000026, offset: (desktop/elevation/1/ambient/X, desktop/elevation/1/ambient/Y), radius: desktop/elevation/1/ambient/Blur, spread: desktop/elevation/1/ambient/Spread); Effect(type: DROP_SHADOW, color: #0000004D, offset: (desktop/elevation/1/key/X, desktop/elevation/1/key/Y), radius: desktop/elevation/1/key/Blur, spread: desktop/elevation/1/key/Spread)`                                                                                                 | `#00000026 0px 1px 3px 1px; #0000004d 0px 1px 2px 0px`  |
| `desktop/elevation/2` | `Effect(type: DROP_SHADOW, color: #00000026, offset: (desktop/elevation/2/ambient/X, desktop/elevation/2/ambient/Y), radius: desktop/elevation/2/ambient/Blur, spread: desktop/elevation/2/ambient/Spread); Effect(type: DROP_SHADOW, color: #0000004D, offset: (desktop/elevation/2/key/X, desktop/elevation/2/key/Y), radius: desktop/elevation/2/key/Blur, spread: desktop/elevation/2/key/Spread)`                                                                                                 | `#00000026 0px 2px 6px 2px; #0000004d 0px 1px 2px 0px`  |
| `desktop/elevation/3` | `Effect(type: DROP_SHADOW, color: #0000004D, offset: (desktop/elevation/3/ambient/X, desktop/elevation/3/ambient/Y), radius: desktop/elevation/3/ambient/Blur, spread: desktop/elevation/3/ambient/Spread); Effect(type: DROP_SHADOW, color: #00000026, offset: (desktop/elevation/3/key/X, desktop/elevation/3/key/Y), radius: desktop/elevation/3/key/Blur, spread: desktop/elevation/3/key/Spread)`                                                                                                 | `#0000004d 0px 1px 3px 0px; #00000026 0px 4px 8px 3px`  |
| `desktop/elevation/4` | `Effect(type: DROP_SHADOW, color: #0000004D, offset: (desktop/elevation/1/elevation/4/ambient/X, desktop/elevation/1/elevation/4/ambient/Y), radius: desktop/elevation/1/elevation/4/ambient/Blur, spread: desktop/elevation/1/elevation/4/ambient/Spread); Effect(type: DROP_SHADOW, color: #00000026, offset: (desktop/elevation/1/elevation/4/key/X, desktop/elevation/1/elevation/4/key/Y), radius: desktop/elevation/1/elevation/4/key/Blur, spread: desktop/elevation/1/elevation/4/key/Spread)` | `#0000004d 0px 2px 3px 0px; #00000026 0px 6px 10px 4px` |
| `desktop/elevation/5` | `Effect(type: DROP_SHADOW, color: #0000004D, offset: (desktop/elevation/5/ambient/X, desktop/elevation/5/ambient/Y), radius: desktop/elevation/5/ambient/Blur, spread: desktop/elevation/5/ambient/Spread); Effect(type: DROP_SHADOW, color: #00000026, offset: (desktop/elevation/5/key/X, desktop/elevation/5/key/Y), radius: desktop/elevation/5/key/Blur, spread: desktop/elevation/5/key/Spread)`                                                                                                 | `#0000004d 0px 4px 4px 0px; #00000026 0px 8px 12px 6px` |

### Paint Styles

| Variable Name                           | Value / Definition                              | Preview                                         |
| :-------------------------------------- | :---------------------------------------------- | :---------------------------------------------- |
| `desktop/admin/yellow` (paint style)    | `#ffdea6`                                       | `#ffdea6`                                       |
| `desktop/gen_AI/gradient` (paint style) | `GRADIENT_LINEAR(#d3e3fdff@0%, #e7f8edff@100%)` | `GRADIENT_LINEAR(#d3e3fdff@0%, #e7f8edff@100%)` |
