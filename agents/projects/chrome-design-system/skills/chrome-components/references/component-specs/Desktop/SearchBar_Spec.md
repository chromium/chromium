# SearchBar Spec (Desktop)

This document maps the specifications of the **SearchBar** (Desktop) component
across Figma and code.

______________________________________________________________________

## Overview

The **Search Bar** is a pill-shaped search input on Chrome Desktop, shown inside
a `base-container` strip (for example, at the top of a side panel). It has a
leading search icon, placeholder or entered text, and a trailing clear button
once text is entered. Figma models `Default` and `Text Entered` states; WebUI
implements it with `<cr-toolbar-search-field>` (pill, wide layout) and
`<cr-search-field>` (underlined or outlined field); C++ Views has no search
field control.

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                            | C++ Views (Desktop) | WebUI (Desktop)                                                                                                                                                                                                                                                                                    |
| :----------------- | :--------------------------------------------------------------------------------------------------------------------------------------------------------- | :------------------ | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Search Field` (component set, 2 variants; nested `.base.SearchBar`)                                                                                       | *(No equivalent)*   | `<cr-toolbar-search-field>`<br>`<cr-search-field>`                                                                                                                                                                                                                                                 |
| **Source Files**   | [Figma Link: `Search Field` (`280:26687`)](https://www.figma.com/design/qj3RvxSvSMVdw4tcH8GVMX/CDDS-Design-Kit---Core-UI--Chrome-?node-id=280-26687&m=dev) | *(None)*            | [ui/webui/resources/cr_elements/cr_toolbar/cr_toolbar_search_field.ts](//src/ui/webui/resources/cr_elements/cr_toolbar/cr_toolbar_search_field.ts)<br>[ui/webui/resources/cr_elements/cr_search_field/cr_search_field.ts](//src/ui/webui/resources/cr_elements/cr_search_field/cr_search_field.ts) |

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes: `State` (Default | Text Entered).

| Feature / Variant               | Figma Component                                           | C++ Views (Desktop) | WebUI (Desktop)                                                                                                    |
| :------------------------------ | :-------------------------------------------------------- | :------------------ | :----------------------------------------------------------------------------------------------------------------- |
| **Pill search field**           | `.base.SearchBar` → `Search Bar` (`36px` pill)            | *(No equivalent)*   | `<cr-toolbar-search-field>` wide layout (`:host(:not([narrow]))`, `36px`, `border-radius: 100px`)                  |
| **Container strip**             | `.base.SearchBar` frame (`base-container`, `8px` padding) | —                   | Not part of the element; the host page provides it (e.g. side panel `margin: var(--sp-body-padding)`)              |
| **Empty (placeholder)**         | `State=Default` (placeholder "Search")                    | —                   | `label` property → `#prompt`; `hasSearchText = false`                                                              |
| **Text entered**                | `State=Text Entered`                                      | —                   | `hasSearchText = true` (`CrSearchFieldMixinLit`); clear button shown                                               |
| **Leading search icon**         | `search` (`20px`)                                         | —                   | `<cr-icon-button id="icon" iron-icon="cr:search">` (overridable with `iconOverride`)                               |
| **Trailing clear button**       | `cancel` (`20px`), only in `Text Entered`                 | —                   | `<cr-icon-button id="clearSearch" iron-icon="cr:cancel-filled">`                                                   |
| **Hovered State**               | *(Not modeled in Figma)*                                  | —                   | `:host(:hover:not([search-focused_], [narrow])) #stateBackground`                                                  |
| **Focused State**               | *(Not modeled in Figma)*                                  | —                   | `search-focused_` attribute styling                                                                                |
| **Disabled State**              | *(Not modeled in Figma)*                                  | —                   | `:host([disabled])` (`opacity: var(--cr-disabled-opacity)`)                                                        |
| **Collapsed (narrow)**          | *(Not modeled in Figma)*                                  | —                   | `<cr-toolbar-search-field narrow>` (icon button that expands on click)                                             |
| **Underlined / outlined field** | *(Not modeled in Figma)*                                  | —                   | `<cr-search-field>`: underline by default; `36px` outlined field with `4px` radius under `[settings-refresh-2026]` |
| **Search debouncing**           | *(Not modeled in Figma)*                                  | —                   | `CrSearchFieldMixinLit` fires `search-changed` after a delay (overridable)                                         |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

| Design Attribute          | Figma Design Token                                                          | C++ Views (Desktop) | WebUI (`<cr-toolbar-search-field>`, wide)                                                                                                                                                                                             |
| :------------------------ | :-------------------------------------------------------------------------- | :------------------ | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| **Strip Background**      | `--desktop/sys/base-colors/base-container` (`#edf2fa`)                      | —                   | Host page background                                                                                                                                                                                                                  |
| **Strip Padding**         | `--desktop/spacing/8` (`8px`)                                               | —                   | Host page margin (side panel: `var(--sp-body-padding)`)                                                                                                                                                                               |
| **Pill Background**       | `--desktop/sys/base-colors/base-container-elevated` (`#ffffff`)             | —                   | `--cr-toolbar-search-field-background` → `--color-toolbar-search-field-background` (fallback `--cr-fallback-color-base-container`); side panel sets `--color-side-panel-search-field-background` (→ `kColorSysBaseContainerElevated`) |
| **Placeholder Text**      | `--desktop/sys/surface-colors/on-surface-subtle` (`#474747`)                | —                   | `--color-toolbar-search-field-foreground-placeholder` (→ `kColorSysOnSurfaceSubtle`), fallback `--cr-secondary-text-color`                                                                                                            |
| **Entered Text**          | `--desktop/sys/surface-colors/on-surface` (`#1f1f1f`)                       | —                   | `--color-toolbar-search-field-foreground` (→ `kColorSysOnSurface`), fallback `--cr-fallback-color-on-surface`                                                                                                                         |
| **Icons (search, clear)** | `--desktop/sys/surface-colors/on-surface-subtle` (`#474747`)                | —                   | `--color-toolbar-search-field-icon` (→ `kColorSysOnSurfaceSubtle`), fallback `--cr-secondary-text-color`                                                                                                                              |
| **Hover Overlay**         | *(Not modeled in Figma)*                                                    | —                   | `--color-toolbar-search-field-background-hover` (→ `kColorSysStateHoverDimBlendProtection`), fallback `--cr-hover-background-color`                                                                                                   |
| **Typography**            | `desktop/body/four` (medium): `--desktop/font/body`, `500`, `12px` / `18px` | —                   | `#searchTerm` / `input`: `font-size: 12px`; `font-weight: 500`; `line-height: 185%`                                                                                                                                                   |
| **Height**                | `36px`                                                                      | —                   | `height: 36px` (wide); `40px` host otherwise                                                                                                                                                                                          |
| **Horizontal Padding**    | `--desktop/spacing/10` (`10px`); `--desktop/spacing/4` vertical             | —                   | `padding: 0 6px` plus the `28px` icon button container                                                                                                                                                                                |
| **Icon–Text Gap**         | `--desktop/spacing/4` (`4px`)                                               | —                   | Spacing from the `28px` icon button container                                                                                                                                                                                         |
| **Icon Size**             | `20px`                                                                      | —                   | `--cr-icon-button-icon-size: 20px`; `--cr-icon-button-size: var(--cr-toolbar-icon-container-size, 28px)`                                                                                                                              |
| **Corner Radius**         | `--desktop/corner-radius/fully-rounded` (`999px`)                           | —                   | `--cr-toolbar-search-field-border-radius: 100px`                                                                                                                                                                                      |
| **Width**                 | `320px` strip (sample)                                                      | —                   | `--cr-toolbar-field-width` (default `680px`); side panel uses `width: auto`                                                                                                                                                           |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. Pill background differs outside the side panel

Figma's pill is `base-container-elevated`. In the browser,
`ui::kColorToolbarSearchFieldBackground` is overridden to `kColorSysSurface4` in
[material_chrome_color_mixer.cc](//src/chrome/browser/ui/color/material_chrome_color_mixer.cc),
and the CSS fallback is `--cr-fallback-color-base-container`. Only side panels
match Figma, by setting `--cr-toolbar-search-field-background` to
`--color-side-panel-search-field-background` (→
`kColorSysBaseContainerElevated`).

### 2. Two WebUI search elements with different looks

`<cr-toolbar-search-field>` matches the Figma pill in its wide layout.
`<cr-search-field>` renders an underlined field by default and a `36px` outlined
field with a `4px` radius when `[settings-refresh-2026]` is set; neither is a
pill. Features choose between them, so search fields look different across WebUI
surfaces.

### 3. Line height and inner spacing

Figma uses an `18px` line height with `10px` horizontal padding and a `4px`
icon–text gap. `<cr-toolbar-search-field>` uses `line-height: 185%` (about
`22px` at `12px`) and positions the icon inside a `28px` icon button with `6px`
host padding, so the text starts slightly further from the edge than in Figma.

### 4. No Views control

There is no search field in `ui/views/controls/`; native surfaces build one from
`views::Textfield` with custom icons and backgrounds.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. Interactive states not in Figma

Figma only models `Default` and `Text Entered`. Code also has hover
(`#stateBackground`), focus (`search-focused_`), disabled and narrow (collapsed
to an icon) states, plus a spinner (`spinner-active`) for pending searches.

### 2. Clear icon glyph

Figma uses the outlined `cancel` symbol; `<cr-toolbar-search-field>` uses
`cr:cancel-filled`.

### 3. Container strip is a page responsibility

Figma bundles the `base-container` strip and its `8px` padding into
`.base.SearchBar`. In code the element is only the pill; the page provides the
surrounding background and margin.

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- Use the search bar to filter or search content on the current page or panel.
  Place it at the top of the content it filters.
- Use a short, specific placeholder ("Search bookmarks", "Search history") and
  keep the leading search icon so the field is recognizable when empty.
- Show the clear button only when there's text, and let results update as the
  user types.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **WebUI (`<cr-toolbar-search-field>`)**: the native `<input>` is labelled by
  the visible prompt (`aria-labelledby="prompt"`); set `label` to a meaningful
  string. The clear button gets its name from `clear-label` (used as its
  `title`), so always set it. `Escape` clears the field and blurs the input.
- **WebUI (`<cr-search-field>`)**: wraps `<cr-input type="search">`; set `label`
  for the accessible name.
- **C++ Views**: no shared control; a custom search field should use
  `views::Textfield` with an accessible name and a placeholder, plus an
  accessible clear button.

### 3. Icon Usage Guidelines

- Use the `20px` search icon (leading) and the clear icon (trailing) in
  `on-surface-subtle`; don't add other trailing icons unless they act on the
  query.
- When replacing the leading icon (`iconOverride`), keep it clearly related to
  searching.
