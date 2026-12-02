# Toast Spec (Desktop)

This document maps the specifications of the **Toast** (Desktop) component
across Figma and code.

______________________________________________________________________

## Overview

Toasts are brief, non-blocking messages that confirm a user action or announce
an automated action Chrome took. Desktop has two flavors: **Top Chrome Toasts**
(a pill-shaped C++ Views bubble anchored to the toolbar, with an optional action
button and close/overflow button) and **WebUI Toasts** (a rounded-rect
`<cr-toast>` shown at the bottom of a WebUI page, with an optional text action).

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                                                                                                                                                                                              | C++ Views (Desktop)                                                                                                                                                                                    | WebUI (Desktop)                                                                                                                                                                                                                                      |
| :----------------- | :--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Top Chrome Toasts`<br>`WebUI Toast`                                                                                                                                                                                                                                                                                         | `toasts::ToastView`                                                                                                                                                                                    | `<cr-toast>`<br>`<cr-toast-manager>`                                                                                                                                                                                                                 |
| **Source Files**   | [Figma Link: `Top Chrome Toasts` (`16164:5231`)](https://www.figma.com/design/qj3RvxSvSMVdw4tcH8GVMX/Chrome-Desktop--Core--Design-Kit?node-id=16164-5231&m=dev)<br>[Figma Link: `WebUI Toast` (`21450:8493`)](https://www.figma.com/design/qj3RvxSvSMVdw4tcH8GVMX/Chrome-Desktop--Core--Design-Kit?node-id=21450-8493&m=dev) | [chrome/browser/ui/toasts/toast_view.h](//src/chrome/browser/ui/toasts/toast_view.h)<br>[chrome/browser/ui/toasts/api/toast_specification.h](//src/chrome/browser/ui/toasts/api/toast_specification.h) | [ui/webui/resources/cr_elements/cr_toast/cr_toast.ts](//src/ui/webui/resources/cr_elements/cr_toast/cr_toast.ts)<br>[ui/webui/resources/cr_elements/cr_toast/cr_toast_manager.ts](//src/ui/webui/resources/cr_elements/cr_toast/cr_toast_manager.ts) |

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes:

- `Top Chrome Toasts`: `Variant` (Default | w/Button)
- `WebUI Toast`: no variant properties (label + text action "Undo")

| Feature / Variant          | Figma Component                              | C++ Views (Desktop)                                                                                    | WebUI (Desktop)                                                                                |
| :------------------------- | :------------------------------------------- | :----------------------------------------------------------------------------------------------------- | :--------------------------------------------------------------------------------------------- |
| **Icon + label only**      | `Top Chrome Toasts Variant=Default`          | `ToastSpecification::Builder(icon, string_id)`                                                         | N/A (WebUI Toast has no icon)                                                                  |
| **With action button**     | `Top Chrome Toasts Variant=w/Button`         | `Builder::AddActionButton()` → `views::MdTextButton` (`ui::ButtonStyle::kProminent` + color overrides) | Slotted `<cr-button>` restyled as text button by `cr_toast.css`                                |
| **Close button**           | `close` icon button in `Variant=w/Button`    | `Builder::AddCloseButton()` (required when an action button exists)                                    | N/A (caller must slot one manually)                                                            |
| **Overflow menu**          | Documented in Anatomy (#6), no Figma variant | `Builder::AddMenu()` → `kMoreVertIcon` button + `MenuModelAdapter`                                     | N/A                                                                                            |
| **Throbber (in progress)** | Not modeled                                  | `Builder::SetHasThrobber()` → `views::Throbber` in place of icon                                       | N/A                                                                                            |
| **Text action ("Undo")**   | `WebUI Toast`                                | N/A                                                                                                    | `<cr-toast><div>…</div><cr-button>Undo</cr-button></cr-toast>`                                 |
| **Auto-dismiss**           | 4–8 s (usage docs)                           | `ToastController` timers (`toast_features.h`)                                                          | `duration` property (ms; `0` = persistent). Paused while focus is inside the toast (see §6.2). |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

| Design Attribute                 | Figma Design Token                                                                      | C++ Views (Desktop)                                                                                                  | WebUI (Desktop)                                                             |
| :------------------------------- | :-------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------- | :-------------------------------------------------------------------------- |
| **Top Chrome container bg**      | `--desktop/sys/surface-colors/inverse-surface-primary`                                  | `ui::kColorToastBackgroundProminent` (→ `kColorSysInverseSurfacePrimary`)                                            | N/A                                                                         |
| **WebUI container bg**           | `--desktop/sys/surface-colors/inverse-surface`                                          | `ui::kColorToastBackground` (→ `kColorSysInverseSurface`, unused by view)                                            | `--color-toast-background` (fallback `--cr-fallback-color-inverse-surface`) |
| **Label / icon foreground**      | `--desktop/sys/surface-colors/inverse-on-surface`                                       | `ui::kColorToastForeground`                                                                                          | `--color-toast-foreground`                                                  |
| **Action text / button outline** | `--desktop/sys/surface-colors/inverse-primary`                                          | `ui::kColorToastButton` (text + stroke override)                                                                     | `--color-toast-button`                                                      |
| **Label typography**             | `desktop/special/button` (13px / 20px, Medium 500)                                      | `views::Label` default context (verify against button style)                                                         | Inherited; `line-height: 20px`                                              |
| **WebUI label typography**       | `desktop/body/three (medium)` (13px / 20px, 500)                                        | N/A                                                                                                                  | Inherited font, `line-height: 20px`                                         |
| **Top Chrome height**            | `min-h: 48px`                                                                           | `DISTANCE_TOAST_BUBBLE_HEIGHT` = 48                                                                                  | N/A                                                                         |
| **WebUI min height**             | 52px (instance)                                                                         | N/A                                                                                                                  | `min-height: 52px`                                                          |
| **Horizontal padding**           | Top Chrome: `--desktop/spacing/14`; WebUI: `--desktop/spacing/16`                       | Left `DISTANCE_TOAST_BUBBLE_MARGIN_LEFT` = 12 (+2 icon side margin); right 16 / 6 / 10 depending on trailing element | `padding: 0 16px`                                                           |
| **Icon ↔ label gap**             | `--desktop/spacing/6`                                                                   | `DISTANCE_TOAST_BUBBLE_LEADING_ICON_SIDE_MARGINS` = 2 each side + child spacing 4                                    | N/A                                                                         |
| **Label ↔ trailing gap**         | `--desktop/spacing/14`, then `--desktop/spacing/8`                                      | `DISTANCE_TOAST_BUBBLE_BETWEEN_LABEL_ACTION_BUTTON_SPACING` = 16                                                     | `margin-inline-start: 32px` on slotted `cr-button`                          |
| **Icon size**                    | 20px                                                                                    | `DISTANCE_TOAST_BUBBLE_ICON_SIZE` = 20                                                                               | N/A                                                                         |
| **Action button**                | Outlined, 36px tall, `px 16 / py 8`, fully rounded                                      | `MdTextButton`, height `DISTANCE_TOAST_BUBBLE_HEIGHT_ACTION_BUTTON` = 36                                             | Text-only, `padding: 8px`, `min-width: 52px`, no border                     |
| **Corner radius**                | Top Chrome: `--desktop/corner-radius/fully-rounded`; WebUI: `--desktop/corner-radius/8` | `set_corner_radius(...)` from layout provider (pill)                                                                 | `border-radius: 8px` (hardcoded)                                            |
| **Elevation**                    | `desktop/elevation/3` (0 4 8 3 @15% + 0 1 3 0 @30%)                                     | Bubble frame shadow (platform default)                                                                               | `box-shadow: 0 2px 4px 0 rgba(0,0,0,.28)` (hardcoded)                       |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

- **Two separate implementations**: Top Chrome toasts are registered
  declaratively (`ToastRegistry` + `ToastSpecification`, shown via
  `ToastController`); WebUI toasts are imperative custom elements with slotted
  content. There is no shared token layer for shape or elevation.
- **Elevation mismatch (WebUI)**: `cr-toast` uses a single hardcoded shadow
  rather than the two-layer `desktop/elevation/3` effect in Figma.
- **Hardcoded radius (WebUI)**: `border-radius: 8px` is literal, not a `--cr-*`
  shape token.
- **Padding deltas (Views)**: Figma uses 14px horizontal padding with 6px icon
  gap; Views composes 12px left margin + 2px icon margins + per-trailing-element
  right margins (16 label / 6 action / 10 close/menu). Totals approximate but
  don't map 1:1 to Figma spacing tokens.
- **Positioning**: Figma: top-center, overlapping the toolbar by 50%. WebUI:
  `position: fixed; bottom: 0` with 24px margin, start-aligned (LTR left / RTL
  right).

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

- **Action button style**: Figma shows an outlined pill button; Views achieves
  this by overriding `MdTextButton` (`kProminent` style with bg = toast bg,
  stroke/text = `kColorToastButton`). WebUI's action is a borderless text button
  (`!important` overrides on slotted `cr-button`) – matches the `WebUI Toast`
  Figma component, not the Top Chrome one.
- **Overflow menu & throbber**: Supported in Views but not modeled as Figma
  variants (overflow only in Anatomy docs).
- **Close button requirement**: Figma rule "close X required when an action is
  present" is enforced in Views (`toast_specification.cc`), not in WebUI.
- **Interaction states**: Figma `States` layers exist for the button/icon button
  but hovered/pressed/focused specs are not exposed as variants. Views uses ink
  drop + `FocusRing`; WebUI swaps to `--cr-focus-outline-inverse-color` and
  suppresses hover background.
- **Truncation**: Figma: label never wraps, truncates in narrow windows. Views
  label elides; WebUI wraps within `max-width: 568px`.

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- Use toasts only to confirm an action with no other visual feedback, or to
  announce an automated action. Never for user education/feature promotion (use
  IPH).
- Only one toast at a time (enforced by `ToastController` / `cr-toast-manager`).
- Keep action button labels to 1–2 words (e.g., "Undo"). Have at most one
  action, which should be useful (e.g., shortcut to the feature surface) and
  never the only path to a core use case.
- Auto-dismiss after 4–8 s; allow longer for assistive tech users.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **WebUI**: `cr-toast.show()` re-adds `role="alert"` so screen readers announce
  each show; slotted actions must be focusable `cr-button`s with clear labels.
- **WebUI auto-hide**: `cr-toast` doesn't auto-hide while focus is inside it. A
  `focusin` event cancels the auto-hide timer, and `focusout` restarts it with
  the full `duration`.
- **Action labels**: Because the visible label is short, give the action an
  optional `aria-label` that covers both the toast message and the action, so
  that when focus moves to the button the toast is read too (e.g., "Undo saving
  bookmark" rather than just "Undo").
- **Views**: toast is a bubble dialog; action/close/menu buttons expose element
  identifiers (`kToastActionButton`, `kToastCloseButton`, `kToastMenuButton`),
  native focus rings, and accessible names. Actionable toasts can be focused via
  keyboard (`SetToastAsActionable`).
- Don't let toasts block content or toolbar interaction.

### 3. Icon Usage Guidelines

- Top Chrome toast icon represents the **feature**, not the function — reuse the
  icon from the Chrome menu, toolbar, or settings (e.g., Translate,
  Performance).
- Close uses `vector_icons::kCloseIcon`; overflow uses `kMoreVertIcon` (rounded
  icon set).
- WebUI toasts do not include icons.
