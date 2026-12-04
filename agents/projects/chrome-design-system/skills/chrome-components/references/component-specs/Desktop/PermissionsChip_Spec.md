# PermissionsChip Spec (Desktop)

This document maps the specifications of the **PermissionsChip** (Desktop)
component across Figma and code.

______________________________________________________________________

## Overview

The **Permissions Chip** is a pill-shaped button in the location bar (omnibox)
that requests a site permission or shows that a permission is in use or blocked.
Figma models `Primary`, `Error` and `Neutral` color variants, each as a filled
(`Important`) or unfilled (`Default`) chip, with or without a text label, in
`Default`, `Hovered` and `Pressed` states. It is implemented by
`PermissionChipView` (C++ Views) and `<permission-chip>` (WebUI toolbar).

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                              | C++ Views (Desktop)                                                                                                                                                                                                                                                                    | WebUI (Desktop)                                                                                                                            |
| :----------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Permissions Chip` (component set, 30 variants)                                                                                                              | `PermissionChipView`                                                                                                                                                                                                                                                                   | `<permission-chip>`                                                                                                                        |
| **Source Files**   | [Figma Link: `Permissions Chip` (`288:7602`)](https://www.figma.com/design/qj3RvxSvSMVdw4tcH8GVMX/CDDS-Design-Kit---Core-UI--Chrome-?node-id=288-7602&m=dev) | [chrome/browser/ui/views/permissions/chip/permission_chip_view.h](//src/chrome/browser/ui/views/permissions/chip/permission_chip_view.h)<br>[chrome/browser/ui/views/permissions/chip/permission_chip_theme.h](//src/chrome/browser/ui/views/permissions/chip/permission_chip_theme.h) | [chrome/browser/resources/webui_toolbar_shared/permission_chip.ts](//src/chrome/browser/resources/webui_toolbar_shared/permission_chip.ts) |

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes: `Variant` (Primary | Error | Neutral) × `Importance`
(Important | Default) × `Icon Only?` (No | Yes) × `State` (Default | Hovered |
Pressed). `Neutral` exists only with `Importance=Default`.

| Feature / Variant               | Figma Component                           | C++ Views (Desktop)                                                                               | WebUI (Desktop)                                                                                         |
| :------------------------------ | :---------------------------------------- | :------------------------------------------------------------------------------------------------ | :------------------------------------------------------------------------------------------------------ |
| **Primary, filled**             | `Variant=Primary`, `Importance=Important` | `PermissionChipTheme::kInUseActivityIndicator` (in-use indicator)                                 | `--chip-bg-color` / `--chip-fg-color` set from the C++ chip state                                       |
| **Primary, unfilled**           | `Variant=Primary`, `Importance=Default`   | `PermissionChipTheme::kNormalVisibility` (permission request / confirmation chip)                 | Default colors (`--color-omnibox-chip-background`, `--color-omnibox-chip-foreground-normal-visibility`) |
| **Error, filled**               | `Variant=Error`, `Importance=Important`   | *(No equivalent theme)*                                                                           | *(No equivalent)*                                                                                       |
| **Error, unfilled**             | `Variant=Error`, `Importance=Default`     | `PermissionChipTheme::kOnSystemBlockedActivityIndicator` (blocked at the OS level)                | Colors set from the C++ chip state                                                                      |
| **Neutral**                     | `Variant=Neutral`, `Importance=Default`   | `PermissionChipTheme::kLowVisibility` (quiet chip, denied decision) / `kBlockedActivityIndicator` | Colors set from the C++ chip state                                                                      |
| **Icon + Label**                | `Icon Only?=No`                           | Expanded chip (`AnimateExpand()`)                                                                 | `#chip` without `collapsed`; `#message[visible]`                                                        |
| **Icon Only**                   | `Icon Only?=Yes`                          | Collapsed chip (`AnimateCollapse()`, `IsFullyCollapsed()`)                                        | `#chip[collapsed]`                                                                                      |
| **Default State**               | `State=Default`                           | `Button::STATE_NORMAL`                                                                            | No pseudo-class                                                                                         |
| **Hovered State**               | `State=Hovered`                           | Ink drop highlight (`ConfigureInkDropForRefresh2023()`, `kColorOmniboxChipInkDropHover`)          | `#chip:hover::before` overlay                                                                           |
| **Pressed State**               | `State=Pressed` (circular ripple)         | Ink drop ripple (`kColorOmniboxChipInkDropRipple`)                                                | `:host(:active)` / `#chip::after` pressed layer                                                         |
| **Focused State**               | *(Not modeled in Figma)*                  | `views::FocusRing` (from `views::MdTextButton`)                                                   | `#chip:focus-visible` (`2px` solid `--cr-focus-outline-color`, `outline-offset: 2px`)                   |
| **Expand / Collapse Animation** | *(Not modeled in Figma)*                  | `gfx::SlideAnimation` owned by `PermissionChipView`, triggered by `ChipController`                | `padding-inline-end` transition (`350ms` expand, `250ms` collapse)                                      |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

| Design Attribute                   | Figma Design Token                                                                                 | C++ Views (Desktop)                                                                                                         | WebUI (Desktop)                                                                              |
| :--------------------------------- | :------------------------------------------------------------------------------------------------- | :-------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------- |
| **Primary filled Background**      | `--desktop/sys/primary-colors/primary` (`#0b57d0`)                                                 | `kColorOmniboxChipInUseActivityIndicatorBackground` (→ `kColorSysPrimary`)                                                  | `--chip-bg-color` (from C++)                                                                 |
| **Primary filled Text & Icon**     | `--desktop/sys/primary-colors/on-primary` (`#ffffff`)                                              | `kColorOmniboxChipInUseActivityIndicatorForeground` (→ `kColorSysOnPrimary`)                                                | `--chip-fg-color` (from C++)                                                                 |
| **Error filled Background / Text** | `--desktop/sys/error-colors/error` (`#b3261e`) / `--desktop/sys/error-colors/on-error` (`#ffffff`) | *(None)*                                                                                                                    | *(None)*                                                                                     |
| **Unfilled Background**            | `--desktop/sys/base-colors/base-container-elevated` (`#ffffff`)                                    | `kColorOmniboxChipBackground` (→ `kColorSysBaseContainerElevated`)                                                          | `--color-omnibox-chip-background`                                                            |
| **Primary unfilled Text & Icon**   | `--desktop/sys/primary-colors/primary` (`#0b57d0`)                                                 | `kColorOmniboxChipForegroundNormalVisibility` (→ `kColorSysPrimary`)                                                        | `--color-omnibox-chip-foreground-normal-visibility`                                          |
| **Error unfilled Text & Icon**     | `--desktop/sys/error-colors/error` (`#b3261e`)                                                     | `kColorOmniboxChipOnSystemBlockedActivityIndicatorForeground` (→ `kColorSysError`)                                          | `--chip-fg-color` (from C++)                                                                 |
| **Neutral Text & Icon**            | `--desktop/sys/surface-colors/on-surface` (`#1f1f1f`)                                              | `kColorOmniboxChipForegroundLowVisibility` / `kColorOmniboxChipBlockedActivityIndicatorForeground` (→ `kColorSysOnSurface`) | `--chip-fg-color` (from C++)                                                                 |
| **Hover Overlay (unfilled)**       | `--desktop/sys/state-colors/state-hover-dim-blend-protection` (`#062e6f2e`)                        | `kColorOmniboxChipInkDropHover` (→ `kColorSysStateHoverDimBlendProtection`)                                                 | `--color-omnibox-chip-ink-drop-hover`                                                        |
| **Hover Overlay (filled)**         | `--desktop/sys/state-colors/state-hover-on-prominent` (`#fdfcfb1a`)                                | Same `kColorOmniboxChipInkDropHover` as unfilled                                                                            | Same `--color-omnibox-chip-ink-drop-hover` as unfilled                                       |
| **Pressed Ripple**                 | Ripple layer (`60px` circle)                                                                       | `kColorOmniboxChipInkDropRipple` (→ `kColorSysStateRippleNeutralOnSubtle`)                                                  | `--color-omnibox-chip-ink-drop-ripple` on `#chip::after`                                     |
| **Typography**                     | `desktop/body/four` (medium): `--desktop/font/body`, `500`, `12px` / `18px`                        | `views::style::CONTEXT_BUTTON_MD`, `STYLE_BODY_4_EMPHASIS`                                                                  | `--omnibox-chip-font-family` / `--omnibox-chip-font-size` / `--omnibox-chip-font-weight`     |
| **Height**                         | `24px`                                                                                             | Set by the location bar layout                                                                                              | `calc(var(--location-bar-height) - var(--location-bar-page-info-icon-vertical-padding) * 2)` |
| **Padding (with label)**           | `--desktop/spacing/6` start, `--desktop/spacing/10` end, `--desktop/spacing/4` vertical            | `kLocationBarChipPadding` (`4`) on all sides                                                                                | `4px` block and start, `8px` end (`--location-bar-chip-padding × 2`)                         |
| **Padding (icon only)**            | `--desktop/spacing/4` (`4px`)                                                                      | `kLocationBarChipPadding` (`4`)                                                                                             | `#chip[collapsed]`: `4px` end                                                                |
| **Icon Size**                      | `16px`                                                                                             | `kLocationBarChipIconSize` (`16`)                                                                                           | `--location-bar-chip-icon-size`                                                              |
| **Icon–Label Gap**                 | `--desktop/spacing/4` (`4px`)                                                                      | `SetImageLabelSpacing(kLocationBarChipPadding)` (`4`)                                                                       | Spacing on `#icon` when the message is visible                                               |
| **Corner Radius**                  | `--desktop/corner-radius/fully-rounded` (`999px`)                                                  | `kLocationBarChildCornerRadius` (`12`; trailing radius changes when the divider is shown)                                   | `--location-bar-child-corner-radius`                                                         |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. No filled `Error` chip

Figma's `Variant=Error, Importance=Important` (red fill, white text) has no
`PermissionChipTheme`. The only error-colored chip in code is
`kOnSystemBlockedActivityIndicator`, which is unfilled (red text on
`base-container-elevated`).

### 2. One hover color for filled and unfilled chips

Figma uses `state-hover-on-prominent` on filled chips and
`state-hover-dim-blend-protection` on unfilled chips. Views and WebUI apply
`kColorOmniboxChipInkDropHover` (→ `state-hover-dim-blend-protection`) to every
theme, so hovering the filled in-use indicator darkens it instead of lightening
it.

### 3. Padding and radius come from location bar constants

Figma uses asymmetric padding (`6px` start, `10px` end) and a fully rounded
shape. Views uses `kLocationBarChipPadding` (`4`) on all sides and
`kLocationBarChildCornerRadius` (`12`), which is a pill only while the chip is
`24px` tall. WebUI uses `4px` start and `8px` end. The chip's size therefore
depends on location bar layout constants rather than on chip tokens.

### 4. WebUI colors are pushed from C++

`<permission-chip>` (part of the experimental WebUI toolbar) doesn't pick colors
itself; `permission_chip.ts` sets `--chip-bg-color` and `--chip-fg-color` from
the chip state sent by `WebUIPermissionChip`, falling back to the
`--color-omnibox-chip-*` defaults.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. `Importance` maps to chip purpose, not a setting

In code, the filled/unfilled look follows from what the chip is for (request,
in-use indicator, blocked indicator, quiet prompt) via `PermissionChipTheme` and
the user's decision, not from an "importance" property. The quiet chip and
denied decisions switch the foreground to
`kColorOmniboxChipForegroundLowVisibility`.

### 2. Divider-attached shape

When the permission dashboard shows a divider, `PermissionChipView` changes its
trailing corner radius and padding to join the next chip (`GetCornerRadii()`).
Figma doesn't model this combined shape.

### 3. Focus and animation not in Figma

`State` has no `Focused` value, and the expand/collapse animation between
`Icon Only?=No` and `Icon Only?=Yes` isn't specified in Figma.

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- Use the unfilled `Primary` chip for an active permission request and the
  filled `Primary` chip only to show that a capability (camera, microphone,
  location) is in use right now.
- Use `Neutral` for quiet requests and for permissions the user has denied or
  that are blocked, and the unfilled `Error` chip only when the OS blocks a
  capability that the site was granted.
- Expand the chip with a short label ("Allow location?") when it first appears,
  then collapse to icon only so the location bar stays uncluttered.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **C++ Views (`PermissionChipView`)**: a `views::MdTextButton` with an
  accessible name set from the permission request
  (`GetViewAccessibility().SetName()`); new requests and state changes are
  announced with `AnnounceText()` / `AnnounceAlert()`. Activating the chip opens
  the permission prompt bubble or page info.
- **WebUI (`<permission-chip>`)**: renders a native `<button>` with `aria-label`
  from the chip state's accessibility name, so it works with `Enter` and
  `Space`, and shows a `2px` focus outline.
- Keep the accessible name descriptive even when the chip is collapsed to an
  icon (for example, "Location is in use").

### 3. Icon Usage Guidelines

- Use the `16px` permission icon for the capability (location, camera,
  microphone, notifications), colored with the chip foreground.
- Show the blocked (slashed) icon variant for blocked states; code switches to
  `kColorOmniboxChipForegroundLowVisibility` when `ShouldShowBlockedIcon()` is
  true.
