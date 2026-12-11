# Checkbox Spec (Bling)

This document maps the specifications of the **Checkbox** (Bling) component
across Figma and code.

______________________________________________________________________

## Overview

The **Checkbox** (modeled as **Edit-buttons** in the Bling Design Kit) allows
users to select, remove, or insert items in an editable list across four
circular states (`Unselected`, `Selected`, `Remove`, and `Insert`). Bling has no
standalone shared checkbox class; editable lists rely on native UIKit
`UITableView` / `UITableViewCell` editing controls hosted by
`ChromeTableViewController` / `LegacyChromeTableViewController`, while a few
non-table surfaces render custom SF Symbol circle toggles.

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                     | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                      |
| :----------------- | :-------------------------------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Edit-buttons`                                                                                                                                      | `UITableView` / `UITableViewCell` (native editing controls)<br>`ChromeTableViewController`<br>`LegacyChromeTableViewController`<br>`TableViewCell`                                                                                                                                                                                                                                                                                                                                                                                                                                                                               |
| **Source Files**   | [Figma Link: `Edit-buttons` (`2041:710`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2041-710&m=dev) | [ios/chrome/browser/shared/ui/table_view/chrome_table_view_controller.h](//src/ios/chrome/browser/shared/ui/table_view/chrome_table_view_controller.h)<br>[ios/chrome/browser/shared/ui/table_view/legacy_chrome_table_view_controller.h](//src/ios/chrome/browser/shared/ui/table_view/legacy_chrome_table_view_controller.h)<br>[ios/chrome/browser/shared/ui/table_view/cells/table_view_cell.h](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_cell.h)<br>[ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm](//src/ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm) |

> Source page:
> [`Edit-buttons/Checkboxes` (`2128:6145`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2128-6145)
> — documentation canvas containing the showcase
> (`Core-components/Edit-buttons`, `2128:6633`) and UX guidance
> (`🚧 Guidance/Edit-buttons`, `2156:10816`).
>
> `UITableView` and `UITableViewCell` editing controls come from Apple's UIKit
> framework, not Chromium. Bling list surfaces (such as Bookmarks, Reading List,
> History, Password Manager, Autofill, Site Settings, and Search Engines) opt
> into native multi-select checkboxes via
> `tableView.allowsMultipleSelectionDuringEditing = YES` or single-row editing
> controls via `UITableViewCellEditingStyle`, with selected tinting inherited
> from the app-wide `UIWindow.tintColor` configured in
> [appearance_customization.mm](//src/ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm).
> Feature-local custom SF Symbol checkbox controls exist in non-table or
> non-editing views (such as `OverflowMenuActionToggleStyle`, `GridCell` /
> `GroupGridCell`, `FamilyPickerViewController`, and `AddressBarOptionView`) and
> are detailed in Sections 2–5 below.

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes:

- `Edit-buttons`: `State` (Unselected | Selected | Remove | Insert).

| Feature / Variant               | Figma Component                               | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                            |
| :------------------------------ | :-------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Unselected**                  | `State=Unselected`                            | Native `UITableView` editing mode (`allowsMultipleSelectionDuringEditing = YES`) on an unselected cell (e.g., [bookmarks_home_view_controller.mm](//src/ios/chrome/browser/bookmarks/ui_bundled/home/bookmarks_home_view_controller.mm), [reading_list_table_view_controller.mm](//src/ios/chrome/browser/reading_list/ui_bundled/reading_list_table_view_controller.mm), [base_history_view_controller.mm](//src/ios/chrome/browser/history/ui_bundled/base_history_view_controller.mm)). Custom surfaces use SF Symbol `circle` (`SymbolCircle` / `Image(systemName: "circle")`).                                                                                                                                                                                                                                                                                                                    |
| **Selected**                    | `State=Selected`                              | Native `UITableView` editing mode (`allowsMultipleSelectionDuringEditing = YES`) on a selected cell, tinted by `UIWindow.tintColor`. Custom surfaces use SF Symbol `checkmark.circle.fill` (`SymbolCheckmarkCircleFill` / `Image(systemName: "checkmark.circle.fill")`) in [overflow_menu_action_row.swift](//src/ios/chrome/browser/popup_menu/overflow_menu/ui/overflow_menu_action_row.swift), [grid_cell.mm](//src/ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_cell.mm), [group_grid_cell.mm](//src/ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/group_grid_cell.mm), [family_picker_view_controller.mm](//src/ios/chrome/browser/settings/ui_bundled/password/password_sharing/family_picker_view_controller.mm), and [address_bar_option_item_view.mm](//src/ios/chrome/browser/settings/ui_bundled/address_bar_preference/cells/address_bar_option_item_view.mm). |
| **Remove**                      | `State=Remove`                                | Native `UITableView` editing mode with `UITableViewCellEditingStyleDelete` returned by `tableView:editingStyleForRowAtIndexPath:` when `allowsMultipleSelectionDuringEditing` is `NO` (e.g., [language_settings_table_view_controller.mm](//src/ios/chrome/browser/settings/ui_bundled/language/language_settings_table_view_controller.mm), [aim_srp_debugger_url_view_controller.mm](//src/ios/chrome/browser/cobrowse/debugger/aim_srp_debugger_url_view_controller.mm)).                                                                                                                                                                                                                                                                                                                                                                                                                           |
| **Insert**                      | `State=Insert`                                | Native `UITableView` editing mode with `UITableViewCellEditingStyleInsert` returned by `tableView:editingStyleForRowAtIndexPath:` (only used in an internal debugger, [aim_srp_debugger_url_view_controller.mm](//src/ios/chrome/browser/cobrowse/debugger/aim_srp_debugger_url_view_controller.mm); no production user-facing Bling surface).                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                         |
| **Disabled / Non-editable row** | *(Not modeled)*                               | `tableView:canEditRowAtIndexPath:` returning `NO` (hides the edit button and blocks selection in `LegacyChromeTableViewController#tableView:willSelectRowAtIndexPath:`), `UITableViewCellEditingStyleNone`, or SwiftUI `.disabled(...)` in `OverflowMenuActionRow`.                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                    |
| **Pressed / Highlighted**       | *(Not modeled)*                               | Native UIKit cell selection highlight (`UITableViewCellSelectionStyleDefault`) and tap feedback on the edit control.                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                   |
| **Standalone binary setting**   | *(Not modeled — edit-mode list control only)* | iOS uses `TableViewSwitchItem` (`UISwitch`) for standalone binary settings and consent options (e.g., First Run UMA consent in [uma_table_view_controller.mm](//src/ios/chrome/browser/first_run/uma/ui/uma_table_view_controller.mm)).                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

| Design Attribute              | Figma Design Token                                                                                                                                                                                                                                  | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                |
| :---------------------------- | :-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Selected fill**             | `bling/sys/background/iOS-system/blue-3`<br>(`#0077F7`)                                                                                                                                                                                             | Native `UITableView` multi-select: inherits `UIWindow.tintColor` → `kBlueColor` (`blue_color.colorset`: `#1A73E8` light / `#8AB4F8` dark, set in [appearance_customization.mm](//src/ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm)).<br>`OverflowMenuActionToggleStyle`: `.tint(.chromeBlue)` (`kBlueColor`).<br>`AddressBarOptionView`: `kBlue600Color` (`#1A73E8` / `#8AB4F8`).<br>`FamilyPickerViewController` & `GridCell`: inherit `tintColor` (`kBlueColor`).                                                                                                |
| **Unselected outline**        | `bling/sys/background/color/grey/450`<br>(`#BDC1C6`), `2px` solid stroke                                                                                                                                                                            | Native `UITableView` multi-select: UIKit system-managed unselected ring (non-customizable system gray stroke).<br>Custom SF Symbol `circle`: `Color.grey500` (`#9AA0A6` / `#BDC1C6`) in `OverflowMenuActionToggleStyle`; `kGrey300Color` (`#DADCE0` / `#80868B`) in `FamilyPickerViewController`; `kGrey700Color` (`#5F6368` / `#E8EAED`) in `AddressBarOptionView`; inherited `tintColor` (`kBlueColor`) in `GridCell` / `GroupGridCell`. *(Note: `#BDC1C6` light corresponds to `kGrey400Color` in [semantic_color_names.h](//src/ios/chrome/common/ui/colors/semantic_color_names.h).)* |
| **Remove fill**               | `bling/sys/background/iOS-system/red`<br>(`#FF383C`)                                                                                                                                                                                                | Native `UITableViewCellEditingStyleDelete`: UIKit system red (`UIColor.systemRed`), not Chromium `kRedColor` (`red_600_color.colorset`: `#D93025` / `#F28B82`).                                                                                                                                                                                                                                                                                                                                                                                                                            |
| **Insert fill**               | `bling/sys/background/iOS-system/green`<br>(`#34C759`)                                                                                                                                                                                              | Native `UITableViewCellEditingStyleInsert`: UIKit system green (`UIColor.systemGreen`), not Chromium `kGreenColor` (`green_color.colorset`: `#168037` / `#5BB974`).                                                                                                                                                                                                                                                                                                                                                                                                                        |
| **Inner glyph color**         | `bling/sys/action/white`<br>(`#FFFFFF`)                                                                                                                                                                                                             | Native UIKit editing controls: system-rendered white glyph inside the filled circle.<br>Custom SF Symbol `checkmark.circle.fill`: rendered monochrome/template, so the checkmark is knocked out (transparent) to show the underlying surface rather than an explicit `#FFFFFF` layer.                                                                                                                                                                                                                                                                                                      |
| **Inner glyph symbol**        | SF Symbols `checkmark` (Selected), `minus` (Remove), `plus` (Insert)                                                                                                                                                                                | Native UIKit editing controls: system-drawn checkmark, minus, and plus glyphs.<br>Custom surfaces: SF Symbols `circle` (`SymbolCircle`) and `checkmark.circle.fill` (`SymbolCheckmarkCircleFill`) defined in [symbol_info.mm](//src/ios/chrome/browser/shared/ui/symbols/symbol_info.mm).                                                                                                                                                                                                                                                                                                  |
| **Inner glyph typography**    | `Symbols/Extra Extra Small (Semibold)`: `bling/font/font-family/default` (`SF Pro`), `bling/font/font-weight/semibold` (`590`), `bling/font/font-size/symbols/symbols-extra-extra-large-regular` (`11px`), line height `16px`, letter spacing `0px` | Native UIKit editing controls: system-managed symbol scale (scales with Dynamic Type).<br>Custom surfaces use SF Symbol point sizes (`UIImageSymbolConfiguration`) rather than text font tokens.                                                                                                                                                                                                                                                                                                                                                                                           |
| **Outer frame & padding**     | `24×24px` frame, `bling/shape/spacing/1` (`1px`) padding                                                                                                                                                                                            | Native `UITableView` editing control: UIKit-managed leading edit-control region.<br>Custom surfaces lay out the symbol directly without a `1pt` wrapper inset.                                                                                                                                                                                                                                                                                                                                                                                                                             |
| **Circle size**               | `22×22px`                                                                                                                                                                                                                                           | Native `UITableView` editing control: UIKit system size (~`22–24pt`, scales with Dynamic Type).<br>`FamilyPickerViewController`: `22pt` (`kAccessorySymbolSize`).<br>`AddressBarOptionView`: `18pt` (`kSettingsRootSymbolImagePointSize`).<br>`OverflowMenuActionToggleStyle`: SwiftUI `.imageScale(.large)`.<br>`GridCell` / `GroupGridCell`: `13pt` symbol inside a `25×25pt` (`kGridCellSelectIconSize`) image view.                                                                                                                                                                    |
| **Corner radius**             | `bling/shape/corner-radius/fully-rounded` (`999px`)                                                                                                                                                                                                 | Circular by construction (UIKit system editing control and circular SF Symbols).                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                           |
| **Touch target / Row height** | `24×24px` (touch target not modeled)                                                                                                                                                                                                                | Full `UITableViewCell` row is tappable during editing (`kChromeTableViewCellHeight` = `52pt` minimum in [table_view_cells_constants.mm](//src/ios/chrome/common/ui/table_view/table_view_cells_constants.mm); Apple HIG minimum `44×44pt`).                                                                                                                                                                                                                                                                                                                                                |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. No standalone shared Bling checkbox widget

- **Figma**: Models `Edit-buttons` as an independent reusable component
  (`2041:710`).
- **Bling (iOS)**: There is no shared `ChromeCheckbox` or
  `TableViewCheckboxCell` class. Standard editable lists delegate completely to
  UIKit's `UITableView` editing mode (`allowsMultipleSelectionDuringEditing` and
  `UITableViewCellEditingStyle`), which exposes no public API to customize
  unselected stroke color, circle diameter, or delete/insert fill colors.
  Surfaces outside `UITableView` editing mode (`OverflowMenuActionToggleStyle`,
  `GridCell`, `GroupGridCell`, `FamilyPickerViewController`,
  `AddressBarOptionView`) each hand-roll SF Symbol circle controls
  independently.

### 2. Selected fill color mismatch (iOS System Blue vs. Chrome Blue)

- **Figma**: Uses `bling/sys/background/iOS-system/blue-3` (`#0077F7`).
- **Bling (iOS)**:
  [appearance_customization.mm](//src/ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm)
  overrides `UIWindow.tintColor` app-wide to `kBlueColor` (`#1A73E8` light /
  `#8AB4F8` dark), so both native UIKit multi-select circles and custom
  checkboxes render in Chrome Blue rather than iOS System Blue.

### 3. Fragmented unselected color and sizing in custom implementations

- **Figma**: Specifies one consistent `22pt` circle (in a `24pt` frame) with a
  `2pt` `#BDC1C6` (`bling/sys/background/color/grey/450`) outline.
- **Bling (iOS)**: Custom implementations diverge on both color and size:
  - `FamilyPickerViewController`: `22pt`, `kGrey300Color` (`#DADCE0` /
    `#80868B`).
  - `OverflowMenuActionToggleStyle`: `.imageScale(.large)`, `Color.grey500`
    (`#9AA0A6` / `#BDC1C6`).
  - `AddressBarOptionView`: `18pt`, `kGrey700Color` (`#5F6368` / `#E8EAED`).
  - `GridCell` / `GroupGridCell`: `13pt` symbol scaled into a `25pt` image view,
    inheriting blue tint even when unselected.

### 4. Monochrome SF Symbol knockout vs. explicit white foreground

- **Figma**: Composites a `bling/sys/action/white` (`#FFFFFF`) checkmark over
  the filled circle.
- **Bling (iOS)**: Custom implementations using monochrome/template
  `checkmark.circle.fill` knock the checkmark out as transparent, exposing the
  row background behind the circle instead of guaranteed `#FFFFFF` contrast.

### 5. Figma symbol token naming discrepancy

- **Figma**: The `Symbols/Extra Extra Small (Semibold)` text style binds to
  variables named
  `bling/font/font-size/symbols/symbols-extra-extra-large-regular` (`11px`) and
  `bling/font/line-height/symbols/symbols-extra-extra-large-regular` (`16px`),
  where the variable names say `extra-extra-large-regular` despite storing
  `11px`/`16px` extra-extra-small metrics.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. `State=Insert` is unused in production Bling UI

Figma models `State=Insert` (green circle with `+`) to match
`UITableViewCellEditingStyleInsert`, but in Bling it is only referenced by an
internal cobrowse debugger
([aim_srp_debugger_url_view_controller.mm](//src/ios/chrome/browser/cobrowse/debugger/aim_srp_debugger_url_view_controller.mm)),
with no production user-facing surface.

### 2. Missing interactive and disabled states in Figma

Figma models only the four resting states (`Unselected`, `Selected`, `Remove`,
`Insert`). It does not model disabled/non-editable rows (hidden via
`canEditRowAtIndexPath: = NO` or `UITableViewCellEditingStyleNone`, or dimmed
via SwiftUI `.disabled()`), pressed/highlighted row states, or keyboard focus
rings on iPadOS.

### 3. Leading-edge placement exceptions in custom surfaces

Figma's guidance strictly specifies leading-edge placement and forbids trailing
placement on list items. Native `UITableView` editing controls and
`OverflowMenuActionRow` follow this rule, whereas `FamilyPickerViewController`
places its selection circle in the trailing `accessoryView`, `GridCell` /
`GroupGridCell` places it in the trailing header corner of tab cards, and
`AddressBarOptionView` places it centered beneath an illustration.

### 4. Unmodeled touch target

Figma defines only the `24×24px` visual glyph frame without a minimum touch
target. In code, `UITableView` editing mode makes the entire `52pt+` row
tappable, while standalone custom implementations must ensure a minimum
`44×44pt` hit area.

### 5. Standalone binary options use switches instead of checkboxes

Following iOS conventions, Bling renders standalone boolean settings and consent
toggles (including First Run UMA reporting) with `UISwitch`
(`TableViewSwitchItem`) rather than a checkbox.

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- Use edit buttons to let users select one or more items from a list to
  customize it—for example, to signify an edit view, select multiple items for
  deletion, select several items to add to another list, or group multiple items
  to move them together.
- **Leading-edge placement**: Always place the edit button on the leading edge
  of a list item; do not place edit buttons on the trailing edge of a list item.
- **Pair consistency**: Use the Selected/Unselected pair for multi-selection and
  the Remove/Insert pair for direct row addition or removal according to the
  context of the interaction. Never mix both pairs in the same list or use them
  interchangeably.
- **Control selection**: Use a toggle switch rather than a checkbox for
  standalone settings or consent options that take effect immediately, and use a
  single-select list checkmark for mutually exclusive choices.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **Touch target**: Rely on full-row tap handling in `UITableView` editing mode
  (`kChromeTableViewCellHeight` = `52pt`, exceeding Apple HIG's `44×44pt`
  minimum). Any custom checkbox outside a table row must provide at least a
  `44×44pt` hit target.
- **VoiceOver**: Native `UITableView` multi-select automatically exposes
  selection state (`UIAccessibilityTraitSelected`) on each cell. Custom
  implementations must group the checkbox and label into one accessible element
  (`isAccessibilityElement = YES` on the row/card or
  `.accessibilityElement(children: .combine)` in SwiftUI) and announce
  selected/deselected state via `UIAccessibilityTraitSelected` or
  `accessibilityValue`. Non-editable rows should omit the edit control or
  include `UIAccessibilityTraitNotEnabled`.
- **Dynamic Type**: Native `UITableView` editing controls scale automatically
  with Dynamic Type; custom SF Symbol checkboxes should avoid fixed pixel
  clamping that clips at Accessibility content sizes.
- **Keyboard & iPadOS**: Standard `UITableView` editing mode with
  `allowsMultipleSelectionDuringEditing = YES` automatically supports hardware
  keyboard focus navigation, Space/Return selection toggling, and two-finger pan
  multi-select gestures.
- **Right-to-Left (RTL)**: Native `UITableView` editing controls and Auto Layout
  `leadingAnchor` / SwiftUI `HStack` layouts mirror automatically in RTL
  locales.

### 3. Icon Usage Guidelines

- Prefer UIKit's native `UITableView` editing controls
  (`allowsMultipleSelectionDuringEditing = YES`,
  `UITableViewCellEditingStyleDelete`, `UITableViewCellEditingStyleInsert`)
  rather than manually rendering custom circle icons in table rows.
- When a non-table surface requires a multi-select indicator, use the standard
  SF Symbols `circle` (`SymbolCircle`) for unselected and
  `checkmark.circle.fill` (`SymbolCheckmarkCircleFill`) for selected. Do not
  substitute square checkboxes or arbitrary custom icons.
- Do not combine `checkmark` / empty circle indicators with `minus` / `plus`
  indicators in the same list.
