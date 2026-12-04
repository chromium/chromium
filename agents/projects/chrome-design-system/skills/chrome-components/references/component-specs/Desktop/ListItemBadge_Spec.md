# ListItemBadge Spec (Desktop)

This document maps the specifications of the **ListItemBadge** (Desktop)
component across Figma and code.

______________________________________________________________________

## Overview

The **ListItemBadge** is a small, pill-shaped metadata label shown inside list
rows (for example, the tracked price on a side panel bookmark). It has a leading
small icon and short text, and comes in a neutral `Default` variant and a
tertiary `Updated Status` variant that adds the previous value struck through.
It is implemented by `<sp-list-item-badge>` (WebUI, side panel only); C++ Views
has no equivalent. See also [ListItems_Spec.md](./ListItems_Spec.md), which
covers the badge in the context of a full list row.

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                               | C++ Views (Desktop) | WebUI (Desktop)                                                                                                                            |
| :----------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------ | :------------------ | :----------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `List Item Badge` (component set, 2 variants)                                                                                                                 | *(No equivalent)*   | `<sp-list-item-badge>`                                                                                                                     |
| **Source Files**   | [Figma Link: `List Item Badge` (`280:27248`)](https://www.figma.com/design/qj3RvxSvSMVdw4tcH8GVMX/CDDS-Design-Kit---Core-UI--Chrome-?node-id=280-27248&m=dev) | *(None)*            | [chrome/browser/resources/side_panel/shared/sp_list_item_badge.ts](//src/chrome/browser/resources/side_panel/shared/sp_list_item_badge.ts) |

> [!NOTE] `<sp-list-item-badge>` lives in the side panel's shared resources, not
> in `cr_elements`, so it is only available to side panel WebUIs.

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes: `Variant` (Default | Updated Status). Both variants are
built from the nested `.base.Badge` frame.

| Feature / Variant      | Figma Component                                | C++ Views (Desktop) | WebUI (Desktop)                                                                                       |
| :--------------------- | :--------------------------------------------- | :------------------ | :---------------------------------------------------------------------------------------------------- |
| **Neutral Badge**      | `Variant=Default`                              | *(No equivalent)*   | `<sp-list-item-badge>` *(default)*                                                                    |
| **Updated Badge**      | `Variant=Updated Status`                       | *(No equivalent)*   | `<sp-list-item-badge was-updated>` (reflected `wasUpdated`)                                           |
| **Leading Icon**       | `Icon` (`12px`, `notifications_active` sample) | —                   | Slotted element with an `icon` attribute (e.g. `<cr-icon icon="...">`), styled by `::slotted([icon])` |
| **Current Value**      | Text (`$750` / `$699`)                         | —                   | Default slot content                                                                                  |
| **Previous Value**     | Struck-through text (`$750`, `Updated Status`) | —                   | Child with `slot="previous-badge"` (`text-decoration: line-through`)                                  |
| **Actionable**         | *(Not modeled in Figma)*                       | —                   | `<sp-list-item-badge actionable>` (adds `role="button"`, `tabindex="1"`)                              |
| **Interactive States** | *(None)*                                       | —                   | *(No hover, pressed or focus styling, even when `actionable`)*                                        |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

| Design Attribute        | Figma Design Token                                                                     | C++ Views (Desktop) | WebUI (Desktop)                                                                                        |
| :---------------------- | :------------------------------------------------------------------------------------- | :------------------ | :----------------------------------------------------------------------------------------------------- |
| **Neutral Background**  | `--desktop/sys/container-colors/neutral-container` (`#f2f2f2`)                         | —                   | `--color-side-panel-badge-background` (`kColorSidePanelBadgeBackground` → `kColorSysNeutralContainer`) |
| **Neutral Text & Icon** | `--desktop/sys/surface-colors/on-surface-subtle` (`#474747`)                           | —                   | `--color-side-panel-badge-foreground` (`kColorSidePanelBadgeForeground` → `kColorSysOnSurfaceVariant`) |
| **Updated Background**  | `--desktop/sys/tertiary-colors/tertiary-container` (`#c4eed0`)                         | —                   | `--color-side-panel-badge-background-updated` (→ `kColorSysTertiaryContainer`)                         |
| **Updated Text & Icon** | `--desktop/sys/tertiary-colors/on-tertiary-container` (`#072711`)                      | —                   | `--color-side-panel-badge-foreground-updated` (→ `kColorSysOnTertiaryContainer`)                       |
| **Previous Value Text** | `--desktop/sys/surface-colors/on-surface-subtle` (`#474747`), line-through             | —                   | `--color-side-panel-badge-foreground` (→ `kColorSysOnSurfaceVariant`), `text-decoration: line-through` |
| **Typography**          | `desktop/body/five` (regular): `--desktop/font/body`, `400`, `11px` / `16px`           | —                   | `font-size: 11px`; `line-height: normal`; `font-weight: 400` (updated)                                 |
| **Height**              | `20px` (`16px` line height + `2px` vertical padding)                                   | —                   | `height: 20px`                                                                                         |
| **Padding**             | `--desktop/spacing/2` vertical, `--desktop/spacing/6` start, `--desktop/spacing/8` end | —                   | `padding: 4px 8px 4px 6px`                                                                             |
| **Icon Size & Gap**     | `12px` icon; `--desktop/spacing/4` (`4px`) gap                                         | —                   | `::slotted([icon])` `12px`, `padding-inline-end: 4px`                                                  |
| **Gap Between Values**  | `--desktop/spacing/2` (`2px`)                                                          | —                   | `::slotted([slot=previous-badge])` `padding-inline-start: 2px`                                         |
| **Corner Radius**       | `--desktop/corner-radius/fully-rounded` (`999px`)                                      | —                   | `border-radius: 100px`                                                                                 |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. Neutral foreground token differs

Figma uses `on-surface-subtle` for the neutral text, icon and the struck-through
previous value. Code maps `kColorSidePanelBadgeForeground` to
`kColorSysOnSurfaceVariant`
([material_side_panel_color_mixer.cc](//src/chrome/browser/ui/color/material_side_panel_color_mixer.cc)),
which is a different system token.

### 2. Side-panel-only element, no Views equivalent

The badge is defined in `chrome/browser/resources/side_panel/shared/` and uses
side-panel-specific ColorIds, so other WebUIs (and `<cr-url-list-item>` users
outside the side panel) build their own badges. C++ Views has no list badge;
`views::Badge` is a different component (see [Badge_Spec.md](./Badge_Spec.md)).

### 3. Line height and padding

Figma gets its `20px` height from a `16px` line height plus `2px` vertical
padding. WebUI fixes `height: 20px` with `line-height: normal` and `4px`
vertical padding. The outer size matches, but text baseline position can shift
with the platform font.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. Actionable badges aren't designed

`actionable` turns the badge into a button (`role="button"`) but there is no
hover, pressed or focus styling in either Figma or `sp_list_item_badge.css`. It
also sets `tabindex="1"`, a positive tab index that moves the badge ahead of
normal tab order; `tabindex="0"` is the expected value.

### 2. Updated state is a styling flag only

`was-updated` switches colors but doesn't add the previous value or icon; the
caller must provide the `previous-badge` slot content (see
`power_bookmark_row_item.html.ts`, which shows the tracked price and the
original price when it dropped).

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- Use list item badges for short, glanceable metadata about a row (a price, a
  count, a status). Keep the text to a few characters.
- Use the `Updated Status` (tertiary) variant only for a positive change, and
  show the previous value struck through next to the new one so the change is
  clear without relying on color.
- Show at most one or two badges per row, after the title or description.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **WebUI (`<sp-list-item-badge>`)**: badges are plain text by default and are
  read with the row. When the meaning isn't clear from the text (for example, a
  struck-through price), add visually hidden text or an `aria-label` on the row
  that says "price dropped from $750 to $699".
- Only set `actionable` when the badge does something on its own, and provide an
  accessible name and keyboard activation (`Enter`/`Space`) in the caller, since
  the element only sets `role` and `tabindex`.
- **C++ Views**: no equivalent; native lists that need badges should paint text
  with sufficient contrast and include the badge text in the row's accessible
  name.

### 3. Icon Usage Guidelines

- Use `12px` icons that inherit the badge foreground color (`color: inherit`);
  don't set icon colors directly.
- Keep the icon leading and use it to signal the badge type (for example, a
  notification bell for price tracking).
