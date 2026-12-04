# Badge Spec (Desktop)

This document maps the specifications of the **Badge** (Desktop) component
across Figma and code.

______________________________________________________________________

## Overview

The **Badge** is a small, non-interactive text label, usually the uppercase
"NEW" string, placed next to a menu item or label to call out a new feature. It
has two variants: `Default` (tonal container) and `Cocoa Menu` (primary
container, used for native macOS menus). It is implemented by `views::Badge` /
`views::BadgePainter` (C++ Views) and `<new-badge>` (WebUI).

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                     | C++ Views (Desktop)                                                                                                        | WebUI (Desktop)                                                                                                              |
| :----------------- | :-------------------------------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------- | :--------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Badge` (component set, 2 variants)                                                                                                                 | `views::Badge`<br>`views::BadgePainter`                                                                                    | `<new-badge>`                                                                                                                |
| **Source Files**   | [Figma Link: `Badge` (`280:26503`)](https://www.figma.com/design/qj3RvxSvSMVdw4tcH8GVMX/CDDS-Design-Kit---Core-UI--Chrome-?node-id=280-26503&m=dev) | [ui/views/controls/badge.h](//src/ui/views/controls/badge.h)<br>[ui/views/badge_painter.h](//src/ui/views/badge_painter.h) | [ui/webui/resources/cr_components/help_bubble/new_badge.ts](//src/ui/webui/resources/cr_components/help_bubble/new_badge.ts) |

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes: `Usage` (Default | Cocoa Menu). Both variants are built from
the nested `.base.NEWBadge` frame. The component set also has a `Theme` (Light)
axis. It is redundant, because Figma handles theming through variable modes, and
should be removed.

| Feature / Variant        | Figma Component           | C++ Views (Desktop)                                                                                                                                           | WebUI (Desktop)                                                          |
| :----------------------- | :------------------------ | :------------------------------------------------------------------------------------------------------------------------------------------------------------ | :----------------------------------------------------------------------- |
| **Default (Tonal)**      | `Usage=Default`           | `views::Badge` / `BadgePainter::PaintBadge()` (`kColorBadgeBackground` / `kColorBadgeForeground`)                                                             | `<new-badge>` (`--color-badge-background`)                               |
| **Cocoa Menu (Primary)** | `Usage=Cocoa Menu`        | Native macOS menus only: `MenuControllerCocoaDelegateParams` passes `kColorBadgeInCocoaMenuBackground` / `kColorBadgeInCocoaMenuForeground` to the Cocoa menu | *(No equivalent)*                                                        |
| **Label Text**           | `NEW` (uppercase)         | Caller-supplied `std::u16string` (`Badge(text)` / `SetText()`); menus use `IDS_NEW_BADGE` ("NEW")                                                             | Fixed `newBadgeLabel` string (`IDS_NEW_BADGE`); no slot or text property |
| **Interactive States**   | *(None; non-interactive)* | None (`views::View` subclass, not focusable)                                                                                                                  | None                                                                     |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

| Design Attribute                 | Figma Design Token                                                  | C++ Views (Desktop)                                                                                  | WebUI (Desktop)                                                   |
| :------------------------------- | :------------------------------------------------------------------ | :--------------------------------------------------------------------------------------------------- | :---------------------------------------------------------------- |
| **Default Container Background** | `--desktop/sys/container-colors/tonal-container` (`#d3e3fd`)        | `ui::kColorBadgeBackground` (→ `kColorSysTonalContainer`)                                            | `--color-badge-background` (→ `kColorBadgeBackground`)            |
| **Default Label Color**          | `--desktop/sys/container-colors/on-tonal-container` (`#041e49`)     | `ui::kColorBadgeForeground` (→ `kColorSysOnTonalContainer`)                                          | *(Not set; text color is inherited from the host page)*           |
| **Cocoa Menu Background**        | `--desktop/sys/primary-colors/primary` (`#0b57d0`)                  | `ui::kColorBadgeInCocoaMenuBackground` (→ `kColorSysPrimary`)                                        | *(No equivalent)*                                                 |
| **Cocoa Menu Label Color**       | `--desktop/sys/primary-colors/on-primary` (`#ffffff`)               | `ui::kColorBadgeInCocoaMenuForeground` (→ `kColorSysOnPrimary`)                                      | *(No equivalent)*                                                 |
| **Typography**                   | `desktop/special/label`: `--desktop/font/body`, Bold (`700`), `9px` | `views::style::CONTEXT_BADGE`, `STYLE_SECONDARY`: Bold, `kBadgeSize = 9` (`ui::kBadgeFontSizeDelta`) | `font-size: 9px; font-weight: 700` (hardcoded in `new_badge.css`) |
| **Line Height**                  | `--desktop/line_height/label` (`9px`)                               | Derived from the badge font                                                                          | `line-height: 9px`                                                |
| **Text Transform**               | Uppercase                                                           | None; the string itself is uppercase (`IDS_NEW_BADGE`)                                               | None; the string itself is uppercase                              |
| **Padding**                      | `--desktop/spacing/4` (`4px`) on all sides                          | `BadgePainter::kBadgeInternalPadding = 4` (vertical adjusted by `gfx::AdjustVisualBorderForFont()`)  | `padding: 4px`                                                    |
| **Height**                       | `16px` (fixed)                                                      | Computed from font + padding; Cocoa menus use `kBadgeMinHeightCocoa = 16`                            | Computed: `9px` line height + `2 × 4px` padding = `17px`          |
| **Corner Radius**                | `--desktop/corner-radius/4` (`4px`)                                 | `ShapeContextTokens::kBadgeRadius` → `ShapeSysTokens::kXSmall` (`4`)                                 | `border-radius: 4px` (hardcoded)                                  |
| **Spacing to Adjacent Text**     | *(Not modeled in Figma)*                                            | `BadgePainter::kBadgeHorizontalMargin = 8`                                                           | *(Not set; left to the host layout)*                              |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. WebUI `<new-badge>` doesn't set a label color

- **Figma** pairs `tonal-container` with `on-tonal-container`.
- **C++ Views** paints the text with `kColorBadgeForeground` →
  `kColorSysOnTonalContainer`.
- **WebUI**
  ([new_badge.css](//src/ui/webui/resources/cr_components/help_bubble/new_badge.css))
  sets only `background-color: var(--color-badge-background)`, so the text
  inherits whatever color the host uses. It can lose contrast against the tonal
  container, especially in dark mode. Adding
  `color: var(--color-badge-foreground)` would match Views.

### 2. WebUI badge is not ready for general use

`new_badge.ts` states it "SHOULD NOT BE USED by new features" until it is
integrated with the auto-disappear logic that the Views badge gets from
`user_education::NewBadgeController` (crbug.com/543113387). Today it is used
only by Reading Mode's settings menu.

### 3. Height: fixed `16px` in Figma vs. computed in code

Figma fixes the badge at `16px`. WebUI computes `17px` (`9px` line height plus
`4px` top and bottom padding). Views computes the height from the badge font's
metrics with a font-adjusted vertical inset, so the exact height depends on the
platform font; only the Cocoa path enforces a `16px` minimum
(`kBadgeMinHeightCocoa`).

### 4. Hardcoded values in WebUI

`new_badge.css` hardcodes `9px`, `700`, `4px` padding and `4px` radius instead
of shared typography and shape variables, so it won't follow future token
changes. Views resolves the radius through `LayoutProvider` and the font through
`TypographyProvider`.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. `Cocoa Menu` variant exists only in native macOS menus

`Usage=Cocoa Menu` maps to the `kColorBadgeInCocoaMenu*` colors, which are only
read by
[menu_controller_cocoa_delegate_params.cc](//src/ui/views/controls/menu/menu_controller_cocoa_delegate_params.cc)
for macOS native menus. `views::Badge` / `BadgePainter::PaintBadge()` always
paint the `Default` colors, and WebUI has no primary variant.

### 2. Label is fixed in WebUI

Views takes any text (`Badge(text)`, `SetText()`), so callers can show counts or
other short labels. WebUI's `<new-badge>` always renders `newBadgeLabel` and has
no slot or property for other text.

### 3. Redundant `Theme` variant in Figma

The `Theme` variant axis (only `Light`) is redundant. Figma handles light and
dark theming through variable modes, matching how both code paths resolve colors
through the color pipeline, so the `Theme` variant should be removed.

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- Use the badge to highlight a new feature or entry point. Keep the label to one
  short uppercase word ("NEW") and remove the badge once the feature is no
  longer new, ideally automatically.
- Place the badge after the label it describes (trailing), with the standard
  gap. Don't use it as a button or for critical status; it is decorative and
  non-interactive.
- Use only one badge per menu or list section so it keeps drawing attention.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **Badges are not focusable** on either platform. Make sure the "new" status
  also reaches assistive technology through the accessible name or description
  of the item the badge sits on.
- **WebUI (`<new-badge>`)**: the label is plain text in the shadow DOM, so
  screen readers read it with the surrounding content. Set an explicit label
  color (see gap 1) so the text meets contrast requirements.
- **C++ Views (`views::Badge`)**: paints text directly in `OnPaint()` and
  exposes no accessible role; give the containing view an accessible name that
  includes the badge text when it matters.

### 3. Icon Usage Guidelines

Badges are text-only; don't add icons inside them.
