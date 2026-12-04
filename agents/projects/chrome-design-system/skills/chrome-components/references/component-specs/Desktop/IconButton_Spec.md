# IconButton Spec (Desktop)

This document maps the specifications of the **IconButton** (Desktop) component
across Figma and code.

______________________________________________________________________

## Overview

The **IconButton** is a compact, circular, icon-only button used for secondary
or frequent actions in toolbars, headers, cards and list rows (close, more,
edit). Figma offers two `Size` variants (`16dp` | `20dp`) in `Default`,
`Hovered`, `Focus`, `Pressed` and `Disabled` states. It is implemented by
`views::ImageButton` (C++ Views, via `ImageButton::CreateIconButton()` or the
`image_button_factory.h` helpers) and `<cr-icon-button>` (WebUI).

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                              | C++ Views (Desktop)                                                                                                                                                                                  | WebUI (Desktop)                                                                                                                          |
| :----------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------- | :--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :--------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Icon Buttons` (component set, 10 variants)                                                                                                                  | `views::ImageButton`                                                                                                                                                                                 | `<cr-icon-button>`                                                                                                                       |
| **Source Files**   | [Figma Link: `Icon Buttons` (`20268:1205`)](https://www.figma.com/design/qj3RvxSvSMVdw4tcH8GVMX/CDDS-Design-Kit---Core-UI--Chrome-?node-id=20268-1205&m=dev) | [ui/views/controls/button/image_button.h](//src/ui/views/controls/button/image_button.h)<br>[ui/views/controls/button/image_button_factory.h](//src/ui/views/controls/button/image_button_factory.h) | [ui/webui/resources/cr_elements/cr_icon_button/cr_icon_button.ts](//src/ui/webui/resources/cr_elements/cr_icon_button/cr_icon_button.ts) |

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes: `Size` (16dp | 20dp) × `State` (Default | Hovered | Focus |
Pressed | Disabled). Each variant is built from the nested `.base-IconButtons`
frame.

| Feature / Variant     | Figma Component                     | C++ Views (Desktop)                                                                    | WebUI (Desktop)                                                                             |
| :-------------------- | :---------------------------------- | :------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------ |
| **Small (16dp icon)** | `Size=16dp` (`24px` state halo)     | `ImageButton::CreateIconButton(..., MaterialIconStyle::kSmall)` (`16` icon)            | `--cr-icon-button-icon-size: 16px` + `--cr-icon-button-size: 24px` (no built-in class)      |
| **Large (20dp icon)** | `Size=20dp` (`32px` state halo)     | `ImageButton::CreateIconButton(..., MaterialIconStyle::kLarge)` *(default; `20` icon)* | `<cr-icon-button>` *(default: `20px` icon, `32px` button)*                                  |
| **Other sizes**       | *(Not modeled in Figma)*            | `CreateVectorImageButtonWithNativeTheme(callback, icon, dip_size)` (any `dip_size`)    | Any `--cr-icon-button-size` / `--cr-icon-button-icon-size`                                  |
| **Default State**     | `State=Default`                     | `Button::STATE_NORMAL`                                                                 | No pseudo-class                                                                             |
| **Hovered State**     | `State=Hovered`                     | `Button::STATE_HOVERED` (ink drop highlight; `SetShowInkDropWhenHotTracked(true)`)     | `:host(:hover:not([disabled]))` background                                                  |
| **Focus State**       | `State=Focus`                       | `views::FocusRing` (installed by `views::Button`)                                      | `:host(:focus-visible:focus)` inset `2px` box-shadow (outline in forced colors)             |
| **Pressed State**     | `State=Pressed`                     | `Button::STATE_PRESSED` (ink drop ripple, `SetHasInkDropActionOnClick(true)`)          | `<cr-ripple id="ink">` on pointer down (`CrRippleMixin`)                                    |
| **Disabled State**    | `State=Disabled`                    | `Button::STATE_DISABLED` (`kColorIconDisabled` image)                                  | `<cr-icon-button disabled>` (`opacity: var(--cr-disabled-opacity)`, `pointer-events: none`) |
| **Icon Source**       | Google Symbols glyph (`add` sample) | `gfx::VectorIcon` (`ui::ImageModel::FromVectorIcon`)                                   | `iron-icon="cr:..."` (`<cr-icon>`) or masked image via `--cr-icon-image`                    |
| **RTL Mirroring**     | *(Not modeled in Figma)*            | `ImageButton::SetDrawImageMirrored()` / icon-level `flips_in_rtl`                      | Flips in RTL unless `suppress-rtl-flip` is set                                              |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

| Design Attribute       | Figma Design Token                                                            | C++ Views (Desktop)                                                                                               | WebUI (Desktop)                                                                                             |
| :--------------------- | :---------------------------------------------------------------------------- | :---------------------------------------------------------------------------------------------------------------- | :---------------------------------------------------------------------------------------------------------- |
| **Icon Color**         | `--desktop/sys/surface-colors/on-surface-subtle` (`#474747`)                  | `ui::kColorIcon` (→ `kColorSysOnSurfaceSubtle`)                                                                   | `--cr-icon-button-fill-color: currentColor` (inherited from the host)                                       |
| **Disabled Icon**      | `--desktop/sys/state-colors/state-disabled` (`#1f1f1f61`)                     | `ui::kColorIconDisabled` (`kColorIcon` at `gfx::kDisabledControlAlpha` = `0x61`)                                  | Enabled color at `opacity: var(--cr-disabled-opacity)` (`.38`)                                              |
| **Hover Overlay**      | `--desktop/sys/state-colors/state-hover-on-subtle` (`#1f1f1f0f`, 6%)          | Ink drop highlight, base color `kColorSysOnSurfaceSubtle` (`CreateIconButton`) with default highlight opacity     | `--cr-icon-button-hover-background-color` → `--cr-hover-background-color` (→ `--color-sys-state-hover`)     |
| **Pressed Ripple**     | `--desktop/sys/state-colors/state-ripple-neutral-on-subtle` (`#1f1f1f14`, 8%) | Ink drop ripple, base color `kColorSysOnSurfaceSubtle`                                                            | `--cr-icon-button-active-background-color` → `--cr-active-background-color` (→ `--color-sys-state-pressed`) |
| **Focus Ring**         | `--desktop/sys/primary-colors/primary` (`#0b57d0`)                            | `views::FocusRing` default color                                                                                  | `--cr-icon-button-focus-outline-color` → `--cr-focus-outline-color`                                         |
| **Icon Size**          | `16px` / `20px`                                                               | `kSmallIconSize = 16` / `kLargeIconSize = 20` (`CreateIconButton`)                                                | `--cr-icon-button-icon-size` (default `20px`)                                                               |
| **Button / Halo Size** | `24px` (`16dp`) / `32px` (`20dp`) state layer                                 | Icon + `INSETS_ICON_BUTTON` (`2` each side) → `20` / `24`; factory buttons use `INSETS_VECTOR_IMAGE_BUTTON` (`4`) | `--cr-icon-button-size` (default `32px`)                                                                    |
| **Shape**              | `--desktop/corner-radius/fully-rounded` (`999px`)                             | `InstallRoundRectHighlightPathGenerator()` with `GetCornerRadiusMetric(Emphasis::kMaximum, ...)` (circle)         | `border-radius: 50%`                                                                                        |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. Halo size: Figma vs. `CreateIconButton`

Figma draws the hover, focus and pressed layers at `24px` for `16dp` icons and
`32px` for `20dp` icons. `ImageButton::CreateIconButton()` uses
`INSETS_ICON_BUTTON` (`2`), so its bounds (and ink drop) are only `20` / `24`,
while computing the highlight radius for `24` / `28`. Buttons built with
`image_button_factory.h` use `INSETS_VECTOR_IMAGE_BUTTON` (`4`) instead (`24` /
`28`). WebUI matches Figma's `32px` only at the default size.

### 2. Hover and pressed colors differ in WebUI

- **Figma**: hover `state-hover-on-subtle` (6%), pressed
  `state-ripple-neutral-on-subtle` (8%).
- **WebUI** uses the generic `--cr-hover-background-color`
  (`--color-sys-state-hover`) and `--cr-active-background-color`
  (`--color-sys-state-pressed`). The matching variables
  `--cr-hover-on-subtle-background-color` and
  `--cr-active-neutral-on-subtle-background-color` exist in
  [cr_shared_vars.css](//src/ui/webui/resources/cr_elements/cr_shared_vars.css)
  but aren't the defaults.
- **C++ Views** derives both from the ink drop base color
  (`kColorSysOnSurfaceSubtle`) and the default ink drop opacities rather than
  the state tokens.

### 3. WebUI icon color is inherited

`--cr-icon-button-fill-color` defaults to `currentColor`, so the icon takes the
surrounding text color (often `on-surface`) instead of Figma's
`on-surface-subtle`. Views uses `kColorIcon` (→ `kColorSysOnSurfaceSubtle`),
which matches Figma.

### 4. Disabled treatment

Figma recolors only the icon (`state-disabled`). WebUI fades the whole element
with `opacity: .38`. Views swaps to `kColorIconDisabled`, which is visually
close to Figma.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. No small preset in WebUI

The `16dp` variant has no class or attribute on `<cr-icon-button>`; each caller
overrides `--cr-icon-button-size` and `--cr-icon-button-icon-size`, so sizes
vary across WebUI surfaces.

### 2. Focus indicator shape

Figma's `Focus` state draws a `2px` primary ring around the halo. WebUI draws an
inset `2px` box-shadow inside the button bounds, and Views draws a
`views::FocusRing` around the view's highlight path.

### 3. Many Views construction paths

Views icon buttons are created through `ImageButton::CreateIconButton()`,
`CreateVectorImageButtonWithNativeTheme()`, `CreateVectorImageButton()` +
`SetImageFromVectorIconWithColor()`, or by hand, each with different insets, ink
drop setup and colors. Only `CreateIconButton()` follows the Figma sizes and
colors closely.

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- Use icon buttons for common, recognizable actions where space is tight (close,
  more options, edit, delete). If the meaning isn't obvious from the icon, use a
  text button instead.
- Use `20dp` icons by default and `16dp` icons in dense rows (lists, chips,
  compact headers). Keep a consistent size within a group.
- Avoid crowding: group no more than three or four icon buttons together, and
  keep the halos from overlapping.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **WebUI (`<cr-icon-button>`)**: `role="button"` and `tabindex="0"` on the
  host; activates on `Enter` (keydown) and `Space` (keyup). Always set
  `aria-label` (or `title`); the element sets `aria-disabled` and removes it
  from the tab order when `disabled`.
- **C++ Views (`views::ImageButton`)**: always provide an accessible name.
  `CreateIconButton()` sets it with `GetViewAccessibility().SetName()` and uses
  the same string as the tooltip; other factories leave this to the caller.

### 3. Icon Usage Guidelines

- Use Google Symbols / Chromium vector icons at exactly `16px` or `20px`; don't
  scale icons to fill the halo.
- Let directional icons (back, forward, arrows) mirror in RTL; set
  `suppress-rtl-flip` in WebUI only for icons that must not flip.
- Use one icon per button. For toggles, use `views::ToggleImageButton`
  (`CreateVectorToggleImageButton()`) or swap `iron-icon` on state change, and
  update the accessible name or `aria-pressed` to match.
