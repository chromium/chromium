# FilterChips Spec (Desktop)

This document maps the specifications of the **FilterChips** (Desktop) component
across Figma and code.

______________________________________________________________________

## Overview

**Filter chips** are compact toggle buttons on Chrome Desktop that turn a filter
or option on and off. Each chip has a leading icon and a label; when selected,
the chip fills with the tonal container and its icon becomes a check. They
support `Default`, `Hovered` and `Disabled` states and are implemented by
`<cr-chip>` (WebUI); C++ Views has no shared chip control.

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                            | C++ Views (Desktop)     | WebUI (Desktop)                                                                                              |
| :----------------- | :--------------------------------------------------------------------------------------------------------------------------------------------------------- | :---------------------- | :----------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Filter Chips` (component set, 6 variants)                                                                                                                 | *(No shared component)* | `<cr-chip>`                                                                                                  |
| **Source Files**   | [Figma Link: `Filter Chips` (`280:27253`)](https://www.figma.com/design/qj3RvxSvSMVdw4tcH8GVMX/CDDS-Design-Kit---Core-UI--Chrome-?node-id=280-27253&m=dev) | *(None)*                | [ui/webui/resources/cr_elements/cr_chip/cr_chip.ts](//src/ui/webui/resources/cr_elements/cr_chip/cr_chip.ts) |

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes: `Selected?` (No | Yes) × `State` (Default | Hovered |
Disabled). Each variant is built from the nested `.base.FilterChips` frame.

| Feature / Variant  | Figma Component                                        | C++ Views (Desktop)     | WebUI (Desktop)                                                                        |
| :----------------- | :----------------------------------------------------- | :---------------------- | :------------------------------------------------------------------------------------- |
| **Unselected**     | `Selected?=No`                                         | *(No shared component)* | `<cr-chip>` *(default; `aria-pressed="false"`)*                                        |
| **Selected**       | `Selected?=Yes`                                        | *(No shared component)* | `<cr-chip selected>` (reflected attribute; `aria-pressed="true"`)                      |
| **Default State**  | `State=Default`                                        | —                       | No pseudo-class                                                                        |
| **Hovered State**  | `State=Hovered`                                        | —                       | `button:hover #hoverLayer` overlay                                                     |
| **Pressed State**  | *(Not modeled in Figma)*                               | —                       | `<cr-ripple id="ink">` (`CrRippleMixin`)                                               |
| **Disabled State** | `State=Disabled`                                       | —                       | `<cr-chip disabled>` (`opacity: var(--cr-disabled-opacity)`)                           |
| **Focused State**  | *(Not modeled in Figma)*                               | —                       | `button:focus-visible` (`2px` solid `--cr-focus-outline-color`, `outline-offset: 2px`) |
| **Leading Icon**   | `Close Icon` slot: `notifications_active` (unselected) | —                       | Slotted `<cr-icon>` / `<iron-icon>` (`16px`, colored by `--cr-icon-color`)             |
| **Selected Icon**  | Icon swaps to `check` when `Selected?=Yes`             | —                       | *(No automatic swap; the caller changes the slotted icon)*                             |
| **Label**          | `Label` text                                           | —                       | Slotted text                                                                           |
| **Custom Role**    | *(Not modeled in Figma)*                               | —                       | `chip-role` → `role` on the inner `<button>`; `chip-aria-label` → `aria-label`         |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

| Design Attribute                  | Figma Design Token                                                                                                    | C++ Views (Desktop)                                                                           | WebUI (Desktop)                                                                                                       |
| :-------------------------------- | :-------------------------------------------------------------------------------------------------------------------- | :-------------------------------------------------------------------------------------------- | :-------------------------------------------------------------------------------------------------------------------- |
| **Unselected Background**         | *(None; transparent)*                                                                                                 | *(None)*                                                                                      | `background-color: transparent`                                                                                       |
| **Unselected Outline**            | `--desktop/sys/outline-colors/tonal-outline` (`#a8c7fa`), `1px`                                                       | `ui::kColorChipBorder` (→ `kColorSysTonalOutline`), unused by Views                           | `--color-chip-border` (fallback `--cr-fallback-color-tonal-outline`), `1px`                                           |
| **Unselected Label**              | `--desktop/sys/surface-colors/on-surface` (`#1f1f1f`)                                                                 | `ui::kColorChipForeground` (→ `kColorSysOnSurface`)                                           | `--cr-chip-color` → `--color-chip-foreground` (fallback `--cr-fallback-color-on-surface`)                             |
| **Unselected Icon**               | `--desktop/sys/primary-colors/primary` (`#0b57d0`)                                                                    | `ui::kColorChipIcon` (→ `kColorSysPrimary`)                                                   | `--cr-icon-color` → `--color-chip-icon` (fallback `--cr-fallback-color-primary`)                                      |
| **Selected Background**           | `--desktop/sys/container-colors/tonal-container` (`#d3e3fd`)                                                          | `ui::kColorChipBackgroundSelected` (→ `kColorSysTonalContainer`)                              | `--color-chip-background-selected` (fallback `--cr-fallback-color-tonal-container`); border uses the same color       |
| **Selected Label & Icon**         | `--desktop/sys/container-colors/on-tonal-container` (`#041e49`)                                                       | `ui::kColorChipForegroundSelected` / `kColorChipIconSelected` (→ `kColorSysOnTonalContainer`) | `--color-chip-foreground-selected` / `--color-chip-icon-selected` (fallback `--cr-fallback-color-on-tonal-container`) |
| **Hover Overlay**                 | `--desktop/sys/state-colors/state-hover-on-subtle` (`#1f1f1f0f`, 6%)                                                  | `ui::kColorChipBackgroundHover` (→ `kColorSysStateHoverOnSubtle`)                             | `--cr-hover-on-subtle-background-color` on `#hoverLayer`                                                              |
| **Pressed Ripple**                | *(Not modeled in Figma)*                                                                                              | —                                                                                             | `--cr-active-neutral-on-subtle-background-color` (`#ink`)                                                             |
| **Disabled Outline / Background** | Unselected: `--desktop/sys/state-colors/state-disabled-container` outline; Selected: same token as fill (`#1f1f1f1f`) | —                                                                                             | Enabled colors at `opacity: var(--cr-disabled-opacity)` (`.38`)                                                       |
| **Disabled Label & Icon**         | `--desktop/sys/state-colors/state-disabled` (`#1f1f1f61`)                                                             | —                                                                                             | Enabled colors at `.38` opacity                                                                                       |
| **Typography**                    | `desktop/body/four` (medium): `--desktop/font/body`, `500`, `12px` / `18px`                                           | —                                                                                             | `--cr-chip-font-size: 12px`; `font-weight: 500`; `font-family: inherit`                                               |
| **Height**                        | `28px`                                                                                                                | —                                                                                             | `--cr-chip-height: 28px`                                                                                              |
| **Padding**                       | `--desktop/spacing/8` horizontal (`8px`), `--desktop/spacing/6` vertical (`6px`)                                      | —                                                                                             | `padding: 0 8px` (height fixed by `--cr-chip-height`)                                                                 |
| **Icon–Label Gap**                | `--desktop/spacing/4` (`4px`)                                                                                         | —                                                                                             | `gap: 4px`                                                                                                            |
| **Icon Size**                     | `16px`                                                                                                                | —                                                                                             | `--iron-icon-width` / `--iron-icon-height: 16px`; `--cr-icon-ripple-size: 16px`                                       |
| **Corner Radius**                 | `--desktop/corner-radius/8` (`8px`)                                                                                   | —                                                                                             | `--cr-chip-border-radius: 8px`                                                                                        |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. No C++ Views chip

There is no chip control under `ui/views/controls/`, and the `kColorChip*`
ColorIds in
[material_ui_color_mixer.cc](//src/ui/color/material_ui_color_mixer.cc) are only
consumed by WebUI through the generated `--color-chip-*` variables. Native
surfaces that need a filter chip have to build one (for example from
`views::MdTextButton` or a `LabelButton` with custom backgrounds).

### 2. Disabled state uses opacity, not the disabled tokens

Figma gives disabled chips explicit tokens: `state-disabled-container` for the
outline (unselected) or fill (selected), and `state-disabled` for the label and
icon. `<cr-chip disabled>` keeps the enabled colors and applies
`opacity: var(--cr-disabled-opacity)` (`.38`) to the whole button, so a disabled
selected chip still looks blue-tinted instead of neutral grey.

### 3. Hover color comes from a shared variable, not `kColorChipBackgroundHover`

`ui::kColorChipBackgroundHover` (→ `kColorSysStateHoverOnSubtle`) exists, but
`cr_chip.css` uses `--cr-hover-on-subtle-background-color` for `#hoverLayer`.
Both resolve to the same token today, so the result matches Figma, but the
chip-specific ColorId is unused.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. Selected icon swap is manual

Figma swaps the leading icon to `check` when `Selected?=Yes`. `<cr-chip>` only
renders slotted content, so each feature must change the icon itself (see
`chrome/browser/resources/history/history_filter_chips.html.ts`).

### 2. Pressed and focused states aren't in Figma

`State` has no `Pressed` or `Focused` value. `<cr-chip>` shows a ripple on press
(`CrRippleMixin`) and a `2px` focus outline with a `2px` offset.

### 3. Selected border

Figma removes the outline on selected chips. WebUI keeps the `1px` border but
colors it with the selected background color, so the chip keeps the same outer
size in both states.

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- Use filter chips to toggle filters or options that narrow a set of content,
  usually in a horizontal row (for example, History filters). Several chips can
  be selected at once.
- Don't use filter chips for navigation or one-off actions; use buttons or tabs
  instead.
- Keep labels to one or two words in sentence case, and use a leading icon only
  when it helps recognition. Show a check icon on selected chips so selection
  doesn't rely on color alone.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **WebUI (`<cr-chip>`)**: renders a native `<button>` with `aria-pressed` bound
  to `selected`, so it toggles with `Enter` and `Space` and screen readers
  announce it as a toggle button. Set `chip-aria-label` when the visible label
  isn't descriptive enough, and `chip-role` only when the chip belongs to a
  composite widget (for example `option` inside a `listbox`). Callers must
  update `selected` themselves on click.
- **C++ Views**: there is no chip control. A custom chip should use
  `views::Button` semantics with `ax::mojom::CheckedState` (or the toggle button
  role), a `views::FocusRing`, and an ink drop for hover and press.

### 3. Icon Usage Guidelines

- Use `16px` icons, colored by the chip (`--color-chip-icon` unselected,
  `--color-chip-icon-selected` selected); don't hardcode icon colors.
- Swap the leading icon for a check (`cr:check` or equivalent) when the chip is
  selected, matching Figma.
