# Switch Spec (Bling)

This document maps the specifications of the **Switch** (Bling) component across
Figma and code.

______________________________________________________________________

## Overview

The **Switch** lets users immediately toggle a single binary setting between on
and off states across enabled and disabled appearances. Bling renders switches
with Apple's native UIKit `UISwitch` (and SwiftUI `Toggle` in SwiftUI surfaces),
integrated into shared table rows via `SwitchContentConfiguration`,
`SwitchContentView`, `TableViewSwitchItem`, and `SyncSwitchItem` with app-wide
Chrome Blue active tinting.

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                               | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                        |
| :----------------- | :-------------------------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Switch`                                                                                                                                      | `UISwitch`<br>`SwitchContentConfiguration`<br>`SwitchContentView`<br>`TableViewSwitchItem`<br>`SyncSwitchItem`<br>`Toggle` (SwiftUI)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               |
| **Source Files**   | [Figma Link: `Switch` (`2219:207`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2219-207&m=dev) | [ios/chrome/browser/shared/ui/table_view/content_configuration/switch_content_configuration.h](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/switch_content_configuration.h)<br>[ios/chrome/browser/shared/ui/table_view/content_configuration/switch_content_view.h](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/switch_content_view.h)<br>[ios/chrome/browser/shared/ui/table_view/cells/table_view_switch_item.h](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_switch_item.h)<br>[ios/chrome/browser/settings/ui_bundled/cells/sync_switch_item.h](//src/ios/chrome/browser/settings/ui_bundled/cells/sync_switch_item.h)<br>[ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm](//src/ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm) |

> Source page:
> [`Switch` (`2128:9733`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2128-9733)
> — documentation canvas containing the showcase (`Core-components/Switch`,
> `2306:6800`) and UX guidance (`Guidance/Switch`, `2306:6725`). Main `Switch`
> (`2219:207`) lives in Admin Core container `4095:14757`.
>
> `UISwitch` (UIKit) and `Toggle` (SwiftUI) come from Apple's system frameworks,
> not Chromium. Bling customizes the active track color app-wide via
> `UISwitch.appearance.onTintColor = [UIColor colorNamed:kBlueColor]` in
> [appearance_customization.mm](//src/ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm).
> Legacy `TableViewSwitchCell` has been replaced by `SwitchContentConfiguration`
> and `SwitchContentView`, hosted as `trailingConfiguration` inside
> [TableViewCellContentConfiguration](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/table_view_cell_content_configuration.mm)
> for both modern `TableViewCell` (e.g.,
> [page_info_view_controller.mm](//src/ios/chrome/browser/page_info/ui/page_info_view_controller.mm),
> [notifications_opt_in_view_controller.mm](//src/ios/chrome/browser/push_notification/ui/notifications_opt_in_view_controller.mm))
> and `LegacyTableViewCell` via `TableViewSwitchItem` / `SyncSwitchItem`.
> Non-table surfaces instantiate `UISwitch` or SwiftUI `Toggle` directly (such
> as
> [home_customization_toggle_cell.mm](//src/ios/chrome/browser/home_customization/ui/home_customization_toggle_cell.mm),
> [icon_detail_view.mm](//src/ios/chrome/browser/content_suggestions/ui/cells/icon_detail_view.mm),
> [account_picker_confirmation_screen_view_controller.mm](//src/ios/chrome/browser/account_picker/ui_bundled/account_picker_confirmation/account_picker_confirmation_screen_view_controller.mm),
> [level_up_progress_view.mm](//src/ios/chrome/browser/level_up/ui/level_up_progress_view.mm),
> [page_action_menu_view_controller.mm](//src/ios/chrome/browser/intelligence/page_action_menu/ui/page_action_menu_view_controller.mm),
> and
> [menu_customization_view.swift](//src/ios/chrome/browser/popup_menu/overflow_menu/ui/menu_customization_view.swift)).

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes:

- `Switch` (`2219:207`): `Selected` (True | False) × `Disabled` (False | True).

| Feature / Variant               | Figma Component                                           | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                             |
| :------------------------------ | :-------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| **Selected / On (Enabled)**     | `Selected=True, Disabled=False` (`2219:208`)              | `UISwitch`: `on = YES`, `enabled = YES` (`SwitchContentConfiguration.on = YES, enabled = YES`; `TableViewSwitchItem` / `SyncSwitchItem` `on = YES, enabled = YES`; SwiftUI `Toggle(isOn:)` with bound `true`).                                                                                                                                                                                          |
| **Unselected / Off (Enabled)**  | `Selected=False, Disabled=False` (`2219:212`)             | `UISwitch`: `on = NO`, `enabled = YES` (default state on `SwitchContentConfiguration`, where `on` defaults to `NO` and `enabled` defaults to `YES`).                                                                                                                                                                                                                                                    |
| **Selected / On (Disabled)**    | `Selected=True, Disabled=True` (`21322:19670`)            | `UISwitch`: `on = YES`, `enabled = NO` (`SwitchContentView` preserves `_configuration.on` while setting `_switchView.enabled = NO`; `TableViewSwitchItem` / `SyncSwitchItem` also set `TableViewCellContentConfiguration.textDisabled = YES`).                                                                                                                                                          |
| **Unselected / Off (Disabled)** | `Selected=False, Disabled=True` (`2423:12605`)            | `UISwitch`: `on = NO`, `enabled = NO` (e.g., supervised/policy-restricted sign-in row in [google_services_settings_mediator.mm](//src/ios/chrome/browser/settings/google_services/coordinator/google_services_settings_mediator.mm)).                                                                                                                                                                   |
| **Pressed / Dragging / Active** | *(Not modeled)*                                           | Native `UISwitch` elongates the thumb on press/drag (with iOS 26 Liquid Glass highlight and fluid motion), provides haptic feedback, and emits `UIControlEventValueChanged`.                                                                                                                                                                                                                            |
| **Enterprise-Managed Setting**  | *(Not modeled)*                                           | Settings replaces the switch row with `TableViewInfoButtonItem` showing `IDS_IOS_SETTING_ON` / `IDS_IOS_SETTING_OFF` status text, dimmed labels (`kTextSecondaryColor` / `kTextTertiaryColor`), and an info button opening a managed-policy popover (e.g., [google_services_settings_mediator.mm](//src/ios/chrome/browser/settings/google_services/coordinator/google_services_settings_mediator.mm)). |
| **Mini Switch**                 | *(Mentioned in guidance only; not modeled in `2219:207`)* | *(Not implemented)* — All Bling switches use standard system `UISwitch` / SwiftUI `Toggle` sizing.                                                                                                                                                                                                                                                                                                      |
| **Host Row & Leading Icon**     | *(Not modeled — standalone control only)*                 | `TableViewCellContentConfiguration` composes `title`, `subtitle`, optional leading `ColorfulSymbolContentConfiguration`, and trailing `SwitchContentConfiguration`. Non-table views place `UISwitch` or SwiftUI `Toggle` (with `.labelsHidden()`) at the trailing edge of a horizontal `UIStackView` / `HStack`.                                                                                        |
| **Target-Action / Event Tag**   | *(Not modeled)*                                           | `SwitchContentConfiguration` / `TableViewSwitchItem` / `SyncSwitchItem` bind `target`, `selector`, and `tag` to `UIControlEventValueChanged` on `_switchView`; SwiftUI `Toggle` uses `Binding<Bool>`.                                                                                                                                                                                                   |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

| Design Attribute                        | Figma Design Token                                                                                                                               | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                            |
| :-------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **On Track Background (Enabled)**       | `bling/sys/background/iOS-system/blue-2`<br>(`#0088FF`)                                                                                          | `UISwitch.appearance.onTintColor` → `kBlueColor` ([blue_color.colorset](//src/ios/chrome/common/ui/colors/resources/Assets.xcassets/blue_color.colorset/Contents.json): `#1A73E8` light / `#8AB4F8` dark, Display P3) set in [appearance_customization.mm](//src/ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm); SwiftUI `Toggle` uses `.tint(.chromeBlue)` (`kBlueColor`).                                                                                                                                                     |
| **On Track Background (Disabled)**      | `bling/sys/background/iOS-system/blue-2`<br>(`#0088FF`) at `50%` container opacity                                                               | UIKit system-dimmed `onTintColor` (`kBlueColor`) when `UISwitch.enabled = NO`.                                                                                                                                                                                                                                                                                                                                                                                                                                                                         |
| **Off Track Background (Enabled)**      | `bling/sys/fills_vibrant/switch`<br>(`#C5C5C7`)                                                                                                  | UIKit system-managed `UISwitch` off track (not overridden in Bling; uses iOS system vibrant switch fill).                                                                                                                                                                                                                                                                                                                                                                                                                                              |
| **Off Track Background (Disabled)**     | `bling/sys/fills_vibrant/primary`<br>(`#CCCCCC`) at `50%` container opacity                                                                      | UIKit system-dimmed `UISwitch` off track when `enabled = NO`.                                                                                                                                                                                                                                                                                                                                                                                                                                                                                          |
| **Knob / Thumb Fill**                   | `bling/sys/action/white`<br>(`#FFFFFF`) *(rendered inside `50%` opacity container when disabled)*                                                | UIKit system-managed white thumb (`thumbTintColor` is not customized anywhere in Bling).                                                                                                                                                                                                                                                                                                                                                                                                                                                               |
| **Knob / Thumb Border**                 | Enabled (`2219:208`, `2219:212`): *(None)*<br>Disabled (`21322:19670`, `2423:12605`): `0.5px` solid `bling/ref/color/iOS/black-4%` (`#0000000A`) | UIKit system-managed thumb elevation / Liquid Glass edge treatment (non-customizable).                                                                                                                                                                                                                                                                                                                                                                                                                                                                 |
| **Track Size**                          | `64×28px` fixed (`min/max-w: 64px`, `min/max-h: 28px`)                                                                                           | UIKit intrinsic `UISwitch` size: `61×28pt` on iOS 26+ (golden-tested in [switch_content_configuration_unittest.mm](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/switch_content_configuration_unittest.mm)) and `51×31pt` on iOS 18 and earlier. No fixed width/height overrides in Bling.                                                                                                                                                                                                                                       |
| **Knob Size & Insets**                  | `39×24px` pill; `2px` (`7.14%`) top/bottom inset; `2px` leading inset (Off) / `2px` trailing inset (`left: 23px`, On)                            | UIKit system-managed pill thumb (iOS 26+) or circular thumb (iOS 18 and earlier); non-customizable.                                                                                                                                                                                                                                                                                                                                                                                                                                                    |
| **Corner Radius (Track & Knob)**        | `bling/shape/corner-radius/fully-rounded` (`999px`)                                                                                              | Pill-rounded by construction in UIKit `UISwitch` / SwiftUI `Toggle`.                                                                                                                                                                                                                                                                                                                                                                                                                                                                                   |
| **Touch Target & Host Row Metrics**     | `64×28px` visual frame (touch target not modeled)                                                                                                | `UISwitch` expands its native hit region to meet Apple HIG `44×44pt`. Host rows in [table_view_cell_content_view.mm](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/table_view_cell_content_view.mm) enforce `kChromeTableViewCellHeight = 52pt` minimum height, `16pt` (`kTableViewHorizontalSpacing`) horizontal margins and inter-item spacing, and `11pt` (`kTableViewTwoLabelsCellVerticalSpacing`) vertical padding ([table_view_cells_constants.mm](//src/ios/chrome/common/ui/table_view/table_view_cells_constants.mm)). |
| **Host Row Typography & Disabled Text** | *(Not modeled)*                                                                                                                                  | `TableViewCellContentView`: `UIFontTextStyleBody` (`kTextPrimaryColor`: `#000000` light / `#FFFFFF` dark) for title; `UIFontTextStyleFootnote` (`kTextSecondaryColor`: `rgba(13,13,15,0.66)` light / `rgba(235,235,245,0.60)` dark) for subtitle; `adjustsFontForContentSizeCategory = YES`. Disabled rows set `textDisabled = YES` (`UILabel.enabled = NO`).                                                                                                                                                                                          |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. Active ("On") track color mismatch (iOS System Blue vs. Chrome Blue)

- **Figma**: Uses `bling/sys/background/iOS-system/blue-2` (`#0088FF`) for
  `Selected=True` states.
- **Bling (iOS)**:
  [appearance_customization.mm](//src/ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm)
  overrides `UISwitch.appearance.onTintColor` app-wide to `kBlueColor`
  (`#1A73E8` light / `#8AB4F8` dark), and SwiftUI surfaces explicitly apply
  `.tint(.chromeBlue)`
  ([menu_customization_view.swift](//src/ios/chrome/browser/popup_menu/overflow_menu/ui/menu_customization_view.swift)).
  Additionally,
  [level_up_progress_view.mm](//src/ios/chrome/browser/level_up/ui/level_up_progress_view.mm)
  redundantly re-assigns
  `toggleSwitch.onTintColor = [UIColor colorNamed:kBlueColor]` per instance.

### 2. Track width discrepancy (`64px` Figma vs. `61pt` iOS 26 `UISwitch`) and OS version split

- **Figma**: Models the iOS 26 elongated-pill switch at `64×28px`, while the
  `Guidance/Switch` header (`3101:5786`) still carries an `Inherited from iOS18`
  badge.
- **Bling (iOS)**: Native `UISwitch` has an intrinsic size of `61×28pt` on iOS
  26+ (explicitly verified in
  [switch_content_configuration_unittest.mm](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/switch_content_configuration_unittest.mm))
  and `51×31pt` on iOS 18 and earlier. Because UIKit owns `UISwitch` layout
  geometry, Bling renders `3pt` narrower than Figma on iOS 26 and cannot align
  to a single fixed track width across OS versions.

### 3. Split architecture and stale API documentation after `TableViewSwitchCell` removal

- **Bling (iOS)**: The former `TableViewSwitchCell` class has been removed in
  favor of `SwitchContentConfiguration` + `SwitchContentView` inside
  `TableViewCellContentConfiguration`. However:
  - `TableViewSwitchItem`
    ([table_view_switch_item.h](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_switch_item.h))
    still states it uses `TableViewSwitchCell` and declares an `iconBorderWidth`
    property that `configureCell:` never forwards to
    `ColorfulSymbolContentConfiguration`.
  - Both `TableViewSwitchItem` and `SyncSwitchItem`
    ([sync_switch_item.h](//src/ios/chrome/browser/settings/ui_bundled/cells/sync_switch_item.h))
    still document *"Disabled switches are automatically drawn as in the 'off'
    state"*, whereas
    [switch_content_view.mm](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/switch_content_view.mm)
    preserves `_configuration.on` when `_configuration.enabled = NO` (rendering
    dimmed On or dimmed Off).
  - Older Settings screens still route through `TableViewSwitchItem` /
    `SyncSwitchItem` (`LegacyTableViewCell`), while newer views
    (`PageInfoViewController`, `NotificationsOptInViewController`) configure
    `SwitchContentConfiguration` directly on `TableViewCell`.

### 4. Disabled table switch rows do not expose `UIAccessibilityTraitNotEnabled`

- **Bling (iOS)**: When `enabled = NO`, `SwitchContentConfiguration` clears
  `accessibilityHint` (`nil`) and `TableViewSwitchItem` / `SyncSwitchItem` set
  `textDisabled = YES`, but neither updates `cell.userInteractionEnabled` nor
  propagates `UIAccessibilityTraitNotEnabled` to the combined `TableViewCell` /
  `LegacyTableViewCell` accessibility element
  ([table_view_cell.mm](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_cell.mm),
  [legacy_table_view_cell.mm](//src/ios/chrome/browser/shared/ui/table_view/cells/legacy_table_view_cell.mm)).
  VoiceOver therefore does not automatically announce "dimmed" on disabled
  shared switch rows unless a caller sets `userInteractionEnabled = NO`
  manually.

### 5. Fragmented non-table UIKit and SwiftUI switch wrappers

- **Bling (iOS)**: Outside `UITableView`, feature views instantiate raw
  `UISwitch` or SwiftUI `Toggle` independently with divergent accessibility
  behavior: `MenuCustomizationView` combines row + toggle with
  `.accessibilityElement(children: .combine)`, `HomeCustomizationToggleCell`
  sets `_switch.accessibilityLabel = _title.text` separately from a tappable
  submenu region, and `IconDetailView` disables container aggregation
  (`self.isAccessibilityElement = NO`) so labels and `_toggleSwitch` are focused
  separately.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. Inconsistent off-track tokens and knob stroke in Figma disabled variants

In Figma (`2219:207`), `Selected=False, Disabled=False` uses
`bling/sys/fills_vibrant/switch` (`#C5C5C7`) with no knob stroke, whereas
`Selected=False, Disabled=True` switches to `bling/sys/fills_vibrant/primary`
(`#CCCCCC`) at `50%` opacity and adds a `0.5px` `bling/ref/color/iOS/black-4%`
(`#0000000A`) border to the knob (also present on
`Selected=True, Disabled=True`, but omitted on both enabled states). Native
`UISwitch` keeps one consistent off-track fill and thumb rim/elevation treatment
across enabled and disabled states, applying uniform dimming when disabled.

### 2. Unmodeled interactive, dragging, and Liquid Glass transition states

Figma models only the four static resting combinations (`Selected` ×
`Disabled`). It does not model touch-down knob expansion, interactive drag
scrubbing, iOS 26 Liquid Glass refraction during interaction, or iPadOS hardware
keyboard focus indicators.

### 3. "Mini switch" referenced in Figma guidance has no design or code counterpart

`Guidance/Switch` (`2306:6799`) states *"Within a grouped form, consider using a
mini switch to control the setting in a single row"* (carried over from general
Apple HIG toggle documentation), but neither the Figma `Switch` component set
nor UIKit/Bling offers a mini switch size variant on iOS.

### 4. Enterprise-managed settings substitute a status + info-button row for a disabled switch

While Figma models disabled switches (`Disabled=True`) for non-editable states,
Bling's enterprise-managed settings (e.g.,
[google_services_settings_mediator.mm](//src/ios/chrome/browser/settings/google_services/coordinator/google_services_settings_mediator.mm),
[block_popups_table_view_controller.mm](//src/ios/chrome/browser/settings/ui_bundled/content_settings/block_popups_table_view_controller.mm),
[password_settings_view_controller.mm](//src/ios/chrome/browser/settings/ui_bundled/password/password_settings/password_settings_view_controller.mm))
replace the switch entirely with `TableViewInfoButtonItem` displaying text
status (`On` / `Off`) and an info button that explains the policy restriction.

### 5. Unmodeled Accessibility Dynamic Type stacking

Figma defines only the standalone `64×28px` switch control. In
[table_view_cell_content_view.mm](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/table_view_cell_content_view.mm),
when an Accessibility content size category is active
(`UIContentSizeCategoryIsAccessibilityCategory`), the cell's main stack switches
from horizontal to vertical so the trailing switch moves beneath the title and
subtitle instead of compressing text into narrow columns.

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- **Immediate effect**: A switch's effect should take place immediately when
  toggled, without requiring a separate Save or Confirm button.
- **Binary options only**: Use switches for independent binary settings that are
  either on or off. Do not use switches for mutually exclusive choices where
  only one option in a set can be active at a time (such as a list vs. map
  view); use a single-select list or segmented control instead.
- **Trailing-edge placement**: Always place the switch on the trailing edge of a
  list item. Never place a switch on the leading edge of a list item, and never
  mix switch positions across items within the same list.
- **Visual emphasis**: Prefer a switch for settings that merit greater visual
  weight than a checkbox, reserving checkboxes/edit buttons for multi-selection
  in editable lists.
- **Disabled vs. policy-managed settings**: Use a disabled switch when a setting
  is temporarily unavailable due to a parent dependency or account restriction.
  When a setting is locked by an enterprise policy, pair the current status with
  an informational control that explains why it cannot be changed.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **Shared table rows**: Use `SwitchContentConfiguration` as
  `trailingConfiguration` on `TableViewCellContentConfiguration` (with
  `TableViewCell`) for new table screens, or `TableViewSwitchItem` /
  `SyncSwitchItem` in `LegacyChromeTableViewController` screens. Set
  `cell.selectionStyle = UITableViewCellSelectionStyleNone` so tapping the row
  label does not show a spurious selection highlight.
- **VoiceOver aggregation & activation**: `TableViewCellContentConfiguration`
  treats the row as a single accessible element
  (`isAccessibilityElement = YES`), reads title/subtitle via
  `accessibilityLabel`, exposes localized state via
  `SwitchContentView.accessibilityValue` (`IDS_IOS_SETTING_ON` /
  `IDS_IOS_SETTING_OFF`), supplies `IDS_IOS_TOGGLE_SWITCH_ACCESSIBILITY_HINT`
  (*"Double tap to toggle setting"*) when enabled, and routes
  `accessibilityActivationPoint` directly to the center of the `UISwitch` so
  double-tapping anywhere on the row toggles it. When a switch row is disabled,
  ensure `UIAccessibilityTraitNotEnabled` is also set on the accessible row.
- **SwiftUI & custom UIKit rows**: In SwiftUI, pair `.labelsHidden()`,
  `.tint(.chromeBlue)`, and `.accessibilityElement(children: .combine)` on the
  row container. In custom UIKit views (such as `HomeCustomizationToggleCell` or
  `IconDetailView`), either provide an explicit `accessibilityLabel` on the
  `UISwitch` or aggregate the row and forward `accessibilityActivationPoint`.
- **Touch target & Dynamic Type**: Shared table rows enforce a `52pt` minimum
  height (`kChromeTableViewCellHeight`, exceeding Apple HIG's `44×44pt` minimum)
  and automatically stack the switch vertically below labels at Accessibility
  Dynamic Type sizes (`UIContentSizeCategoryIsAccessibilityCategory`). Keep
  `UILayoutPriorityRequired` horizontal compression resistance on `UISwitch` so
  long text never clips the control.
- **Keyboard, Haptics & RTL**: Native `UISwitch` automatically provides iPadOS
  hardware keyboard focus navigation, Space-bar toggling, system haptics, and
  right-to-left (RTL) mirroring of both trailing placement and thumb motion.

### 3. Icon Usage Guidelines

- Do not place custom icons or glyphs inside the switch track or thumb. On iOS,
  users who enable *Settings → Accessibility → Display & Text Size → On/Off
  Labels* automatically receive system-rendered `I` / `O` indicators from UIKit.
- When a switch row requires a leading category icon, configure it in the row's
  leading slot via `ColorfulSymbolContentConfiguration` on
  `TableViewCellContentConfiguration.leadingConfiguration` (or
  `TableViewSwitchItem.iconImage` / `iconBackgroundColor` / `iconTintColor`)
  rather than modifying the switch control itself.
