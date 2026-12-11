# Radio Buttons Spec (Bling)

This document maps the specifications of the **Radio Buttons** (Bling) component
across Figma and code.

______________________________________________________________________

## Overview

**Radio Buttons** present a set of mutually exclusive options where only one
choice can be active at a time, rendered on iOS (Bling) primarily as a list with
trailing checkmarks (`Radio-buttons`) alongside a secondary circular indicator
(`Circle-radio-button`) for specialized choice surfaces. Chrome iOS has no
standalone radio-button widget; most screens use UIKit's checkmark accessory on
shared `TableViewItem` rows, while specialized choice views render circular SF
Symbol indicators.

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                                                                                                                                                                                          | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                  |
| :----------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Radio-buttons`<br>`Circle-radio-button`                                                                                                                                                                                                                                                                                 | `UITableViewCell`<br>`TableViewItem`<br>`TableViewDetailTextItem`<br>`TableViewTextItem`<br>`TableViewCellContentConfiguration`<br>`SnippetSearchEngineButton`<br>`AddressBarOptionView`                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     |
| **Source Files**   | [Figma Link: `Radio-buttons` (`2240:360`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2240-360&m=dev)<br>[Figma Link: `Circle-radio-button` (`17211:47118`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=17211-47118&m=dev) | [ios/chrome/browser/shared/ui/table_view/cells/table_view_item.h](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_item.h)<br>[ios/chrome/browser/shared/ui/table_view/cells/table_view_detail_text_item.h](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_detail_text_item.h)<br>[ios/chrome/browser/shared/ui/table_view/cells/table_view_text_item.h](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_text_item.h)<br>[ios/chrome/browser/shared/ui/table_view/content_configuration/table_view_cell_content_configuration.h](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/table_view_cell_content_configuration.h)<br>[ios/chrome/browser/search_engine_choice/ui/snippet_search_engine_button.h](//src/ios/chrome/browser/search_engine_choice/ui/snippet_search_engine_button.h)<br>[ios/chrome/browser/settings/ui_bundled/address_bar_preference/cells/address_bar_option_item_view.h](//src/ios/chrome/browser/settings/ui_bundled/address_bar_preference/cells/address_bar_option_item_view.h) |

> Source page:
> [`Radio-buttons` (`2279:4035`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2279-4035)
> — showcase and guidance canvas (including `Guidance/Radio-buttons` `2319:4225`
> and `Core-components/Radio-buttons` `2319:4263`). Main `Radio-buttons`
> (`2240:360`) lives in Admin Core container `4095:14758`; `Circle-radio-button`
> (`17211:47118`) is a `List-item` (`2424:18259`) building block wrapping
> `Edit-buttons` (`2041:710`) and `Separator` (`2223:4431`).
>
> `UITableViewCell` and `UITableViewCellAccessoryCheckmark` (as well as
> `UICellAccessoryCheckmark` for `UICollectionViewListCell`) come from Apple's
> UIKit framework; Chrome sets the app-wide window tint color in
> [appearance_customization.mm](//src/ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm).
> Representative checkmark single-select screens include
> [VoiceSearchTableViewController](//src/ios/chrome/browser/settings/ui_bundled/voice_search_table_view_controller.mm)
> (featured on the Figma guidance page),
> [DataplanUsageTableViewController](//src/ios/chrome/browser/settings/ui_bundled/bandwidth/dataplan_usage_table_view_controller.mm),
> [IncognitoLockViewController](//src/ios/chrome/browser/settings/ui_bundled/privacy/incognito/incognito_lock_view_controller.mm),
> [LanguageDetailsTableViewController](//src/ios/chrome/browser/settings/ui_bundled/language/language_details_table_view_controller.mm),
> [SearchEngineTableViewController](//src/ios/chrome/browser/settings/ui_bundled/search_engine_table_view_controller.mm),
> and
> [TableViewBottomSheetViewController](//src/ios/chrome/browser/shared/ui/bottom_sheet/table_view_bottom_sheet_view_controller.mm).
> For leading-checkmark settings rows with trailing info buttons,
> [PrivacySafeBrowsingMediator](//src/ios/chrome/browser/settings/ui_bundled/privacy/privacy_safe_browsing_mediator.mm)
> uses `TableViewInfoButtonItem` and `TableViewDetailIconItem` with
> `SymbolCheckmark`.

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes:

- `Radio-buttons` (`2240:360`): `Selected` (True | False).
- `Circle-radio-button` (`17211:47118`): `Status` (Selected | Unselected), plus
  optional leading vertical `Separator` (True | False).

| Feature / Variant                   | Figma Component                                           | Bling (iOS)                                                                                                                                                                                      |
| :---------------------------------- | :-------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Selected (Checkmark List)**       | `Radio-buttons`: `Selected=True`                          | `item.accessoryType = UITableViewCellAccessoryCheckmark` (or `UICellAccessoryCheckmark` in `UICollectionViewListCell`); `TableViewTextItem.checked = YES` (legacy `bookmark_blue_check`)         |
| **Unselected (Checkmark List)**     | `Radio-buttons`: `Selected=False`                         | `item.accessoryType = UITableViewCellAccessoryNone` (no trailing glyph rendered)                                                                                                                 |
| **Selected (Circular Radio)**       | `Circle-radio-button`: `Status=Selected`                  | `SnippetSearchEngineButton.checked = YES` (`SymbolCheckmarkCircleFill`) or `AddressBarOptionView.selected = YES` (`SettingsRootSymbol(SymbolCheckmarkCircleFill)`)                               |
| **Unselected (Circular Radio)**     | `Circle-radio-button`: `Status=Unselected`                | `SnippetSearchEngineButton.checked = NO` (`SymbolCircle`) or `AddressBarOptionView.selected = NO` (`SettingsRootSymbol(SymbolCircle)`)                                                           |
| **Vertical Separator**              | `Circle-radio-button`: `Separator` toggle (default shown) | Built into `SnippetSearchEngineButton` (`verticalSeparator` between chevron and `_radioButtonImageView`); omitted in `AddressBarOptionView` and standard table cells                             |
| **Leading Checkmark + Info Button** | *(Not modeled)*                                           | `TableViewInfoButtonItem` / `TableViewDetailIconItem` with leading `SymbolCheckmark` tinted `kBlueColor` when selected or `[UIColor clearColor]` when unselected (`PrivacySafeBrowsingMediator`) |
| **Disabled / Enterprise Managed**   | *(Not modeled)*                                           | `TableViewTextItem.enabled = NO` / `TableViewCellContentConfiguration.textDisabled = YES`, or dimmed `kTextSecondaryColor` / `kTextTertiaryColor` + `TableViewInfoButtonItem`                    |
| **Pressed / Highlighted State**     | *(Not modeled)*                                           | Standard `UITableViewCellSelectionStyleDefault` row highlight; `SnippetSearchEngineButton` applies `kBlueColor` at 10% alpha on touch and when checked                                           |
| **Row Labels & Grouping**           | *(Not modeled — indicator only)*                          | Full row via `TableViewDetailTextItem` / `TableViewTextItem` / `TableViewCellContentConfiguration`; mutual exclusion implemented per view controller (no shared radio-group container)           |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

| Design Attribute                                 | Figma Design Token                                                                                                                                                                                                                                     | Bling (iOS)                                                                                                                                                                                                                                                                                  |
| :----------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Selected Checkmark Color (`Radio-buttons`)**   | Main `2240:360`: `bling/sys/background/iOS-system/blue-2` (`#0088ff`)<br>Showcase `2319:4273` override: `bling/sys/action/secondary` (`#1a73e8`)                                                                                                       | `UIWindow.tintColor` → `kBlueColor` (light `#1a73e8` / dark `#8ab4f8`, Display P3) set in `CustomizeUIAppearance()`; inherited by `UITableViewCellAccessoryCheckmark` and used by leading `SymbolCheckmark`                                                                                  |
| **Selected Circle Fill (`Circle-radio-button`)** | `bling/sys/background/iOS-system/blue-3` (`#0077f7`)                                                                                                                                                                                                   | `kBlueColor` (`#1a73e8` / `#8ab4f8`) in `SnippetSearchEngineButton`; `kBlue600Color` (`#1a73e8` / `#8ab4f8`) in `AddressBarOptionView`                                                                                                                                                       |
| **Selected Circle Checkmark Color**              | `bling/sys/action/white` (`#ffffff`)                                                                                                                                                                                                                   | Rendered as transparent cutout / white inside SF Symbol `checkmark.circle.fill`                                                                                                                                                                                                              |
| **Unselected Indicator Color**                   | `Radio-buttons`: *(None — empty frame)*<br>`Circle-radio-button`: `bling/sys/background/color/grey/450` (`#bdc1c6`) `2px` border                                                                                                                       | Checkmark list: *(None — `UITableViewCellAccessoryNone`)*<br>Circular radio: `kTextQuaternaryColor` (light `rgba(60,60,67,0.30)` / dark `rgba(131,131,142,0.60)`) in `SnippetSearchEngineButton`; `kGrey700Color` (`#5f6368` / `#e8eaed`) in `AddressBarOptionView`                          |
| **Vertical Separator Color & Size**              | `bling/sys/fills_vibrant/secondary` (`#e0e0e0`); `1px` wide × `44px` frame with `bling/shape/spacing/10` (`10px`) top/bottom insets (`24px` visible hairline)                                                                                          | `kGrey300Color` (`#dadce0` / `#80868b`); `kSeparatorThickness = 1pt`, height equal to `searchEngineNameLabelHeight`, `12pt` (`kInnerHorizontalMargin`) gap before radio button (`SnippetSearchEngineButton`)                                                                                 |
| **Checked Row Background Fill**                  | *(Not modeled)*                                                                                                                                                                                                                                        | Table cells: `kGroupedSecondaryBackgroundColor` (`#ffffff` / `#353739`, unchanged when checked)<br>`SnippetSearchEngineButton`: `kBlueColor` @ `0.10` alpha (`kCheckedBackgroundColorAlpha`)                                                                                                 |
| **Disabled Label Colors**                        | *(Not modeled)*                                                                                                                                                                                                                                        | `kTextSecondaryColor` (light `rgba(13,13,15,0.66)` / dark `rgba(235,235,245,0.60)`) for primary text; `kTextTertiaryColor` (light `rgba(60,60,67,0.60)` / dark `rgba(235,235,245,0.30)`) for detail text                                                                                     |
| **Checkmark Glyph & Typography**                 | SF Symbol `checkmark` (`􀆅`); `Headline/Headline (Semibold)` — `bling/font/font-family/default` (`SF Pro`), `Semibold` (590), `17px` size, `22px` line height, `-0.4px` tracking                                                                        | UIKit native `UITableViewCellAccessoryCheckmark` glyph (scales with Dynamic Type); leading checkmark uses `SymbolCheckmark` (`checkmark`) at `17pt`, `UIImageSymbolWeightSemibold`, `UIImageSymbolScaleMedium`                                                                               |
| **Circular Radio Glyph & Size**                  | `22×22px` circle (`bling/shape/corner-radius/fully-rounded` `999px`) + `checkmark` SF Symbol at `Symbols/Extra Extra Small (Semibold)` (`SF Pro` Semibold 590, `11px` / `16px` line height) inside `1px` padding (`bling/shape/spacing/1`) → `24×24px` | SF Symbols `SymbolCheckmarkCircleFill` (`checkmark.circle.fill`) & `SymbolCircle` (`circle`): `20pt` medium (`kRadioButtonImageSize`) in `24×24pt` `UIImageView` (`kRadioButtonSize`) in `SnippetSearchEngineButton`; `18pt` (`kSettingsRootSymbolImagePointSize`) in `AddressBarOptionView` |
| **Container / Touch Target Size**                | `Radio-buttons`: `48×48px` outer, `40×40px` `State-layer` (`bling/shape/spacing/11` `11px` padding, `999px` radius on `Selected=False`)<br>`Circle-radio-button`: `48×44px`                                                                            | Full table row is tappable: `kChromeTableViewCellHeight = 52pt` minimum height, `kTableViewHorizontalSpacing = 16pt` leading padding, `kTrailingMarginWithAccessory = 8pt` before UIKit's `40pt` accessory region (`kTableViewAccessoryWidth`)                                               |
| **Row Label Typography**                         | *(Not modeled)*                                                                                                                                                                                                                                        | `UIFontTextStyleBody` (`kTextPrimaryColor`) for title; `UIFontTextStyleFootnote` (`kTextSecondaryColor`) for subtitle; `adjustsFontForContentSizeCategory = YES` in `TableViewCellContentView`                                                                                               |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. No unified Bling radio-button component or group container

Unlike Desktop (`views::RadioButton` / `<cr-radio-group>`) and Clank
(`RadioButtonWithDescriptionLayout`), Chrome iOS has no shared radio-button or
radio-group class. Every single-selection screen manually enforces mutual
exclusion in `tableView:didSelectRowAtIndexPath:` or its mediator by iterating
items in a section and toggling `accessoryType` between
`UITableViewCellAccessoryCheckmark` and `UITableViewCellAccessoryNone`, or by
implementing bespoke controls (`SnippetSearchEngineButton`,
`AddressBarOptionView`).

### 2. Split visual paradigm and decoupled Figma components

Figma's primary `Radio-buttons` component (`2240:360`) models only the trailing
checkmark, noting *"In iOS, they're displayed as a List with checks"*.
Meanwhile, the circular radio indicator actually used in high-visibility choice
surfaces (`SnippetSearchEngineButton` in the EEA Search Engine Choice screen and
`AddressBarOptionView` in Address Bar settings) is modeled separately as
`Circle-radio-button` (`17211:47118`) inside the `List-item` section by wrapping
`Edit-buttons` (`2041:710`), with no cross-link from the `Radio-buttons`
guidance page.

### 3. Selected blue color divergence (Apple system blue vs. Chrome `kBlueColor`)

- **Figma**: Main `Radio-buttons` (`2240:360`) binds to
  `bling/sys/background/iOS-system/blue-2` (`#0088ff`), and
  `Circle-radio-button` (`17211:47118`) binds to
  `bling/sys/background/iOS-system/blue-3` (`#0077f7`). Notably, the showcase
  instance `2319:4273` on `Core-components/Radio-buttons` already overrides the
  main fill to `bling/sys/action/secondary` (`#1a73e8`).
- **Bling (iOS)**: `CustomizeUIAppearance()` sets `window.tintColor` to Chrome's
  `kBlueColor` (`#1a73e8` light / `#8ab4f8` dark), so both
  `UITableViewCellAccessoryCheckmark` and circular radio indicators render in
  Chrome Blue rather than iOS system blue.

### 4. Unselected circle color fragmentation & misnamed Figma typography variable

- **Unselected circle tint**: Figma specifies `grey/450` (`#bdc1c6`) for the
  unselected ring in `Circle-radio-button`, whereas Bling implementations
  diverge across features: `kTextQuaternaryColor` (`rgba(60,60,67,0.30)` light)
  in `SnippetSearchEngineButton`, `kGrey700Color` (`#5f6368` light) in
  `AddressBarOptionView`, and `kGrey300Color` (`#dadce0` light) in
  `FamilyPickerViewController` (multi-select).
- **Figma variable naming bug**: In `Circle-radio-button` (`17211:47118`), the
  `11px` checkmark text style `Symbols/Extra Extra Small (Semibold)` is bound to
  the misnamed variable
  `bling/font/font-size/symbols/symbols-extra-extra-large-regular` (value `11`,
  line height `16`), which can mislead automated token extraction.

### 5. Legacy `TableViewTextItem.checked` bitmap path

`TableViewTextItem` exposes a `BOOL checked` property that assigns a static
`bookmark_blue_check` image to `cell.accessoryView` instead of using
`UITableViewCellAccessoryCheckmark`. This property has no active callers across
`ios/chrome/` and bypasses UIKit's Dynamic Type scaling and automatic tinting.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. Missing Disabled, Pressed, and Enterprise-Managed states in Figma

Neither `Radio-buttons` nor `Circle-radio-button` models disabled, pressed, or
enterprise-managed states. In code, rows inherit UIKit's tap highlight
(`UITableViewCellSelectionStyleDefault`), `SnippetSearchEngineButton` applies a
10% `kBlueColor` background tint on press and selection, and disabled/managed
options (e.g., `LanguageDetailsTableViewController`,
`PrivacySafeBrowsingMediator`, `IncognitoLockViewController`) dim label colors
to `kTextSecondaryColor` / `kTextTertiaryColor` or swap to
`TableViewInfoButtonItem`.

### 2. Leading-checkmark variant not modeled in Figma

`PrivacySafeBrowsingMediator` places a `17pt` `SymbolCheckmark` in the leading
icon slot (using `kBlueColor` when selected and `[UIColor clearColor]` when
unselected to preserve text alignment) so the trailing slot can host an info
button (`TableViewInfoButtonItem`). Figma only models trailing placement.

### 3. Composite SF Symbols vs. custom drawn circle in `Circle-radio-button`

Figma draws `Circle-radio-button` as a `22×22px` stroked/filled container with a
separate `11px` `checkmark` text layer inside. Bling uses Apple's composite SF
Symbols (`checkmark.circle.fill` and `circle`) at `20pt`
(`SnippetSearchEngineButton`) or `18pt` (`AddressBarOptionView`), so stroke
thickness, checkmark proportion, and Dynamic Type scaling follow Apple's SF
Symbol metrics rather than the Figma vector.

### 4. Hidden artifact in `Selected=False` and touch-target mismatch

- In `Radio-buttons`, `Selected=False` (`2219:252`) retains a hidden `24×24px`
  `circle` layer (`2219:246`) inside a `40×40px` rounded `State-layer` (a
  leftover from Material/Desktop radio specs), even though the unselected state
  is visually empty on iOS.
- Figma frames `Radio-buttons` at `48×48px` and `Circle-radio-button` at
  `48×44px`, whereas in Bling the standalone indicator is never tapped in
  isolation—the entire table row (`>= 52pt` tall via
  `kChromeTableViewCellHeight`) acts as the interactive target.

### 5. Inconsistent VoiceOver selected-state traits across checkmark lists

While some controllers explicitly toggle `UIAccessibilityTraitSelected`
alongside the visual indicator (e.g., `LanguageDetailsTableViewController`,
`SnippetSearchEngineButton`, `QuickDeleteBrowsingDataViewController`), many
settings checkmark lists (e.g., `VoiceSearchTableViewController`,
`DataplanUsageTableViewController`, `IncognitoLockViewController`) set only
`UITableViewCellAccessoryCheckmark` and `UIAccessibilityTraitButton`, relying on
UIKit's default checkmark announcement rather than an explicit selected trait.

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- Use radio buttons (displayed on iOS as a list with checkmarks) when the user
  must choose exactly one option from a mutually exclusive set, ideally in
  groups of two to five visible options.
- Expose all available options directly in the list so users can compare choices
  at a glance; preselect a sensible default whenever one exists.
- Always pair each option with a clear, concise inline label in sentence case
  using parallel phrasing across choices. Never display a standalone checkmark
  or circular indicator without a label.
- Prefer a standard iOS list with trailing checkmarks for settings and picker
  sheets. Reserve the circular radio-button treatment for prominent, structured
  choice screens where an explicit unselected affordance is needed on every row
  (for example, when no option is preselected or each row carries secondary
  expandable controls).
- Use a switch for a single binary on/off preference, and use multi-select
  checkmarks or edit-mode selection circles when more than one option can be
  chosen simultaneously.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **VoiceOver**: Expose each option as a single accessible element covering the
  full row. Combine `UIAccessibilityTraitButton` with
  `UIAccessibilityTraitSelected` on the active option (and
  `UIAccessibilityTraitNotEnabled` on disabled or enterprise-managed options) so
  VoiceOver consistently announces the label, role, and current selection state.
- **Touch targets**: Make the entire row tappable and maintain at least the iOS
  `44pt` HIG minimum height (Bling's `TableViewCellContentView` enforces
  `kChromeTableViewCellHeight = 52pt`).
- **Dynamic Type**: Use `preferredFontForTextStyle:` with
  `adjustsFontForContentSizeCategory = YES` on row labels. Standard
  `TableViewCellContentView` automatically stacks labels vertically and removes
  line limits for accessibility content size categories; custom circular radio
  rows should allow multi-line wrapping without clipping the trailing indicator.
- **Hardware Keyboard / Full Keyboard Access**: Standard `UITableView` and
  `UICollectionView` lists support arrow-key focus and Return/Space activation
  automatically; custom `UIControl` subclasses such as
  `SnippetSearchEngineButton` should preserve standard focus and activation
  handling.

### 3. Icon Usage Guidelines

- Keep the selection indicator fixed to Apple SF Symbols: use the system
  checkmark (`UITableViewCellAccessoryCheckmark` / `SymbolCheckmark`) for
  standard single-select lists, and `SymbolCheckmarkCircleFill`
  (`checkmark.circle.fill`) paired with `SymbolCircle` (`circle`) for circular
  radio rows.
- Do not replace the selection indicator with custom icons or bitmaps (avoid
  legacy static assets like `bookmark_blue_check`). If an option needs an icon
  such as a favicon or category glyph, place it in the row's leading icon slot
  alongside the label rather than inside the selection control.
