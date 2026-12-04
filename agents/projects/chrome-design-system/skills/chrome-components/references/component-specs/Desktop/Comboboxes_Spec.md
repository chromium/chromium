# Comboboxes Spec (Desktop)

This document maps the specifications of the **Comboboxes** (Desktop) component
across Figma and code.

______________________________________________________________________

## Overview

**Comboboxes** are dropdown selection controls on Chrome Desktop that show the
current value and open a menu of choices. Figma models a read-only `Default`
variant and an `Editable Combobox` variant (text input plus trailing icons) in
`Default`, `Hovered`, `Pressed` and `Disabled` states. They are implemented by
`views::Combobox` and `views::EditableCombobox` (C++ Views) and a native
`<select class="md-select">` (WebUI).

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                          | C++ Views (Desktop)                                                                                                                                                                                                                                                                                                                                            | WebUI (Desktop)                                                                                            |
| :----------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :--------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Comboboxes` (component set, 8 variants)                                                                                                                 | `views::Combobox`<br>`views::EditableCombobox`<br>`views::EditablePasswordCombobox`                                                                                                                                                                                                                                                                            | `<select class="md-select">`                                                                               |
| **Source Files**   | [Figma Link: `Comboboxes` (`280:26332`)](https://www.figma.com/design/qj3RvxSvSMVdw4tcH8GVMX/CDDS-Design-Kit---Core-UI--Chrome-?node-id=280-26332&m=dev) | [ui/views/controls/combobox/combobox.h](//src/ui/views/controls/combobox/combobox.h)<br>[ui/views/controls/editable_combobox/editable_combobox.h](//src/ui/views/controls/editable_combobox/editable_combobox.h)<br>[ui/views/controls/editable_combobox/editable_password_combobox.h](//src/ui/views/controls/editable_combobox/editable_password_combobox.h) | [ui/webui/resources/cr_elements/md_select_lit.css](//src/ui/webui/resources/cr_elements/md_select_lit.css) |

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes: `Variant` (Default | Editable Combobox) × `State` (Default |
Hovered | Pressed | Disabled).

| Feature / Variant       | Figma Component                                             | C++ Views (Desktop)                                                                                                                        | WebUI (Desktop)                                                                       |
| :---------------------- | :---------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------ |
| **Read-only Combobox**  | `Variant=Default`                                           | `views::Combobox` (backed by `ui::ComboboxModel`; opens a `MenuRunner` menu)                                                               | `<select class="md-select">` (native popup)                                           |
| **Editable Combobox**   | `Variant=Editable Combobox`                                 | `views::EditableCombobox` (`Textfield` + `Arrow` button; filters the menu as the user types)                                               | *(No equivalent)*                                                                     |
| **Trailing "eye" icon** | Extra `Icon` in `RHS Icons` (`Editable Combobox`)           | `views::EditablePasswordCombobox` (`ToggleImageButton` with `kVisibilityFilledIcon` / `kVisibilityOffFilledIcon`, toggles password reveal) | *(No equivalent)*                                                                     |
| **Dropdown Arrow**      | Trailing `16px` `Icon`                                      | `PaintComboboxArrow()` (`8×4` triangle, `kComboboxArrowPaddingWidth = 4`)                                                                  | `background: url(chrome://resources/images/arrow_down.svg)` (`--md-arrow-width: 7px`) |
| **Default State**       | `State=Default`                                             | `Button::STATE_NORMAL`                                                                                                                     | No pseudo-class                                                                       |
| **Hovered State**       | `State=Hovered`                                             | Ink drop highlight (`ConfigureComboboxButtonInkDrop()`, `kColorComboboxInkDropHovered`)                                                    | `.md-select:hover` background                                                         |
| **Pressed State**       | `State=Pressed` (circular ripple around the trailing icons) | `FloodFillInkDropRipple` from the press point over the whole control (`kColorComboboxInkDropRipple`)                                       | *(No pressed styling; native popup opens)*                                            |
| **Disabled State**      | `State=Disabled`                                            | `View::SetEnabled(false)` (`kColorComboboxBackgroundDisabled`, disabled text color)                                                        | `.md-select[disabled]` (`pointer-events: none`)                                       |
| **Focused State**       | *(Not modeled in Figma)*                                    | `views::FocusRing` (outset disabled: `SetOutsetFocusRingDisabled(true)`)                                                                   | `.md-select:focus` (`2px` solid `--cr-focus-outline-color`, `outline-offset: -1px`)   |
| **Invalid State**       | *(Not modeled in Figma)*                                    | `Combobox::SetInvalid(true)` (border `kColorAlertHighSeverity`, `FocusRing::SetInvalid()`)                                                 | *(No equivalent)*                                                                     |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

| Design Attribute          | Figma Design Token                                                   | C++ Views (Desktop)                                                                                                     | WebUI (Desktop)                                                                                                          |
| :------------------------ | :------------------------------------------------------------------- | :---------------------------------------------------------------------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------- |
| **Container Background**  | *(None; transparent)*                                                | `ui::kColorComboboxBackground` (→ `kColorSysSurface`)                                                                   | `--md-select-bg-color: transparent`                                                                                      |
| **Container Outline**     | `--desktop/sys/outline-colors/neutral-outline` (`#c7c7c7`)           | `ui::kColorComboboxContainerOutline` (→ `kColorSysNeutralOutline`), `kBorderThickness = 1`                              | `--color-combobox-container-outline` (fallback `--cr-fallback-color-neutral-outline`), `1px`                             |
| **Label Text**            | `--desktop/sys/surface-colors/on-surface` (`#1f1f1f`)                | `TypographyProvider` color for `CONTEXT_TEXTFIELD` / `STYLE_PRIMARY`                                                    | `--md-select-text-color: inherit`                                                                                        |
| **Trailing Icons**        | `--desktop/sys/surface-colors/on-surface-subtle` (`#474747`)         | Arrow painted with the label text color; eye icon uses `ui::kColorIcon`                                                 | `arrow_down.svg` (fixed asset color)                                                                                     |
| **Hover Overlay**         | `--desktop/sys/state-colors/state-hover-on-subtle` (`#1f1f1f0f`, 6%) | `ui::kColorComboboxInkDropHovered` (→ `kColorSysStateHoverOnSubtle`)                                                    | `--color-comboxbox-ink-drop-hovered` (typo, see gap 1) → fallback `--cr-hover-on-subtle-background-color`                |
| **Pressed Overlay**       | Ripple layer (no explicit token)                                     | `ui::kColorComboboxInkDropRipple` (→ `kColorSysStateRippleNeutralOnSubtle`)                                             | *(None)*                                                                                                                 |
| **Disabled Background**   | `--desktop/sys/state-colors/state-disabled-container` (`#1f1f1f1f`)  | `ui::kColorComboboxBackgroundDisabled` (`kColorSysStateDisabledContainer` over `kColorComboboxBackground`)              | `--color-combobox-background-disabled` (fallback `--cr-fallback-color-disabled-background`); `border-color: transparent` |
| **Disabled Text & Icons** | `--desktop/sys/state-colors/state-disabled` (`#1f1f1f61`)            | Disabled `TypographyProvider` text color; eye uses `ui::kColorIconDisabled`                                             | `--color-textfield-foreground-disabled` (fallback `--cr-fallback-color-disabled-foreground`)                             |
| **Typography**            | `desktop/body/four`: `--desktop/font/body`, Regular, `12px` / `18px` | `style::CONTEXT_BUTTON` / `STYLE_PRIMARY`                                                                               | `font-size: 12px`; `font-family: inherit`                                                                                |
| **Height**                | `36px`                                                               | `LayoutProvider::GetControlHeightForFont()` (control line height + `2 × DISTANCE_CONTROL_VERTICAL_TEXT_PADDING` (`10`)) | `height: 36px`                                                                                                           |
| **Horizontal Padding**    | `--desktop/spacing/10` (`10px`)                                      | `DISTANCE_TEXTFIELD_HORIZONTAL_TEXT_PADDING` (`10`)                                                                     | `--md-select-side-padding: 10px`                                                                                         |
| **Gap (text to icons)**   | `--desktop/spacing/8` (`8px`); `8px` between trailing icons          | Arrow container `8 + 2 × 4` wide; eye has `kEyePaddingWidth = 4` padding                                                | `padding-inline-end: calc(10px + 7px + 3px)`                                                                             |
| **Corner Radius**         | `--desktop/corner-radius/8` (`8px`)                                  | `ShapeContextTokens::kComboboxRadius` → `ShapeSysTokens::kSmall` (`8`)                                                  | `border-radius: 8px` (hardcoded)                                                                                         |
| **Default Width**         | `203px` (sample)                                                     | Widest model item + arrow container                                                                                     | `--md-select-width` (default `200px`)                                                                                    |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. Misspelled hover variable in WebUI

`md_select_lit.css` reads `--color-comboxbox-ink-drop-hovered` ("comboxbox"),
which doesn't exist, so the hover color always comes from the fallback
`--cr-hover-on-subtle-background-color`. The same typo is copied into
`chrome/browser/resources/settings/site_settings/md_select.css`,
`chrome/browser/resources/compose/app.css` and
`ash/webui/common/resources/cr_elements/md_select.css`. The intended variable is
`--color-combobox-ink-drop-hovered` (→ `kColorComboboxInkDropHovered`).

### 2. Background: transparent in Figma and WebUI, `surface` in Views

Figma has no fill on the `Content` frame and WebUI uses
`--md-select-bg-color: transparent`. `views::Combobox` paints
`kColorComboboxBackground` (→ `kColorSysSurface`), which only matches when the
control sits on a `surface` background.

### 3. Arrow drawing differs on each platform

Figma uses a `16px` icon in `on-surface-subtle`. Views paints an `8×4` triangle
in the label text color (`on-surface`, not `on-surface-subtle`). WebUI uses a
fixed `arrow_down.svg` image (`7px` wide), swapped for a dark asset in dark mode
instead of following a color token.

### 4. WebUI relies on the native `<select>` popup

The menu opened by `.md-select` is the platform's native popup, so option
styling is limited to `--md-select-option-bg-color`. `views::Combobox` opens a
Chrome `MenuRunner` menu styled with the Views menu tokens.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. No editable combobox in WebUI

`Variant=Editable Combobox` maps only to `views::EditableCombobox`. WebUI has no
shared element for a text input with a filtered dropdown; features build their
own from `<cr-input>` and a menu.

### 2. Figma's eye icon is a password-only feature

The second trailing icon in the `Editable Combobox` variant is the
show/hide-password toggle from `views::EditablePasswordCombobox`. A plain
`views::EditableCombobox` shows only the arrow.

### 3. Pressed state shape

Figma draws a circular ripple anchored to the trailing icons. Views floods the
whole control from the press point, and WebUI has no pressed styling.

### 4. States missing from Figma

`State` has no `Focused` or `Invalid` value, although Views supports both
(`FocusRing`, `SetInvalid()`) and WebUI renders a `2px` focus outline.

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- Use a combobox to pick one value from a list of about five or more options.
  For fewer options, prefer radio buttons so all choices are visible.
- Use the editable variant only when users also need to type a value that may
  not be in the list (for example, a username or password).
- Keep option labels short and in sentence case, and always show a selected
  value; use a clear placeholder option rather than an empty control.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **WebUI (`<select class="md-select">`)**: native `<select>` semantics and
  keyboard support (arrow keys, type-ahead, `Enter`/`Space` to open). Pair it
  with a visible `<label>` or `aria-label`; don't rebuild a select from
  `<div>`s.
- **C++ Views (`views::Combobox`)**: exposes `ax::mojom::Role::kComboBoxSelect`
  and the selected value. `Up`/`Down`/`Home`/`End` change the selection; `F4` or
  `Alt+Down` opens the menu (on macOS, `Up`/`Down`/`Space` open it). Set an
  accessible name with `GetViewAccessibility().SetName()` when there's no
  adjacent label.
- **C++ Views (`views::EditableCombobox`)**: the inner `Textfield` takes focus;
  the arrow button is reachable by mouse and exposes an "open" action.

### 3. Icon Usage Guidelines

- Keep the dropdown arrow as the last trailing element; don't replace it with a
  custom icon.
- Only add an extra trailing icon for a real action on the field's value (such
  as the password reveal toggle), and give it an accessible name.
