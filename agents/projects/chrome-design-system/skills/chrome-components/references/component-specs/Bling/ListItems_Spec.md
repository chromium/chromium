# List Items Spec (Bling)

This document maps the specifications of the **List Items** (Bling) component
across Figma and code.

______________________________________________________________________

## Overview

**List Items** are vertically stacked, single-column rows that present text,
leading media or icons, and trailing values, controls, or disclosure indicators
inside grouped and plain lists, supporting selection, deletion, swipe actions,
and reordering. On iOS (Bling), standard rows are built with a compositional
`UIContentConfiguration` architecture (`TableViewCellContentConfiguration` and
`TableViewCellContentView`) hosted in `TableViewCell` / `LegacyTableViewCell`
and wrapped by shared `TableViewItem` subclasses, alongside specialized views
for numbered instruction lists (`InstructionView`) and account rows
(`TableViewAccountItem`).

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                          | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              |
| :----------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `List-item`<br>`List-Settings`<br>`Leading-list`<br>`.Trailing-list`<br>`Icon-container-list`<br>`Image-thumbnail`<br>`.Profile-list-item`<br>`.Swipe-actions`                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                           | `TableViewCellContentConfiguration`<br>`TableViewCellContentView`<br>`TableViewCell`<br>`LegacyTableViewCell`<br>`TableViewItem`<br>`TableViewDetailIconItem`<br>`TableViewDetailTextItem`<br>`TableViewTextItem`<br>`TableViewURLItem`<br>`TableViewSwitchItem`<br>`TableViewInfoButtonItem`<br>`TableViewImageItem`<br>`TableViewMultiDetailTextItem`<br>`InstructionView`<br>`TableViewAccountItem`                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                   |
| **Source Files**   | [Figma Link: `List-item` (`19602:62527`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=19602-62527&m=dev)<br>[Figma Link: `List-Settings` (`11469:62799`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=11469-62799&m=dev)<br>[Figma Link: `Leading-list` (`2416:3523`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2416-3523&m=dev)<br>[Figma Link: `.Trailing-list` (`2416:2893`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2416-2893&m=dev)<br>[Figma Link: `Icon-container-list` (`10094:24622`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=10094-24622&m=dev)<br>[Figma Link: `Image-thumbnail` (`2389:12397`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2389-12397&m=dev)<br>[Figma Link: `.Profile-list-item` (`4514:7558`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=4514-7558&m=dev)<br>[Figma Link: `.Swipe-actions` (`19596:80727`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=19596-80727&m=dev) | [ios/chrome/browser/shared/ui/table_view/content_configuration/table_view_cell_content_configuration.h](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/table_view_cell_content_configuration.h)<br>[ios/chrome/browser/shared/ui/table_view/content_configuration/table_view_cell_content_view.h](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/table_view_cell_content_view.h)<br>[ios/chrome/browser/shared/ui/table_view/cells/table_view_cell.h](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_cell.h)<br>[ios/chrome/browser/shared/ui/table_view/cells/legacy_table_view_cell.h](//src/ios/chrome/browser/shared/ui/table_view/cells/legacy_table_view_cell.h)<br>[ios/chrome/browser/shared/ui/table_view/cells/table_view_item.h](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_item.h)<br>[ios/chrome/browser/shared/ui/table_view/cells/table_view_detail_icon_item.h](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_detail_icon_item.h)<br>[ios/chrome/browser/shared/ui/table_view/cells/table_view_detail_text_item.h](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_detail_text_item.h)<br>[ios/chrome/browser/shared/ui/table_view/cells/table_view_text_item.h](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_text_item.h)<br>[ios/chrome/browser/shared/ui/table_view/cells/table_view_url_item.h](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_url_item.h)<br>[ios/chrome/browser/shared/ui/table_view/cells/table_view_switch_item.h](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_switch_item.h)<br>[ios/chrome/browser/shared/ui/table_view/cells/table_view_info_button_item.h](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_info_button_item.h)<br>[ios/chrome/browser/shared/ui/table_view/cells/table_view_image_item.h](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_image_item.h)<br>[ios/chrome/browser/shared/ui/table_view/cells/table_view_multi_detail_text_item.h](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_multi_detail_text_item.h)<br>[ios/chrome/common/ui/instruction_view/instruction_view.h](//src/ios/chrome/common/ui/instruction_view/instruction_view.h)<br>[ios/chrome/browser/authentication/ui_bundled/cells/table_view_account_item.h](//src/ios/chrome/browser/authentication/ui_bundled/cells/table_view_account_item.h) |

> Source page:
> [`List-item` (`2225:3814`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2225-3814)
> (contains `Guidance/List-item` `2423:8062` and `Core-components/List-item`
> `2424:18259`). Main components live in the Admin Core container
> [`List-item` (`4095:14474`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=4095-14474&m=dev)
> (marked `PRODUCTION STATUS: IOS26`), which also houses supporting building
> blocks `.Price` (`2389:12785`), `.Icon-list-number` (`6229:10321`), `.Grabber`
> (`2393:14999`), `Safety` (`2394:15253`), `Circle-radio-button`
> (`17211:47118`), `.Stepper` (`2396:3081`), `.Decrement` (`19570:20848`),
> `.Increment` (`19570:20849`), `.Date-and-time` (`2407:3914`), `.Icon-list`
> (`2424:9510`), `.Icon-circle` (`4356:15559`), and `.Profile-letter`
> (`4356:13692`).
>
> Related Bling sub-configurations, constants & helpers:
> [chrome_content_configuration.h](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/chrome_content_configuration.h),
> [chrome_main_content_configuration.h](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/chrome_main_content_configuration.h),
> [colorful_symbol_content_configuration.h](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/colorful_symbol_content_configuration.h)
> /
> [colorful_symbol_content_view.mm](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/colorful_symbol_content_view.mm),
> [image_content_configuration.h](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/image_content_configuration.h)
> /
> [image_content_view.mm](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/image_content_view.mm),
> [favicon_content_configuration.h](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/favicon_content_configuration.h)
> /
> [favicon_content_view.mm](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/favicon_content_view.mm),
> [switch_content_configuration.h](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/switch_content_configuration.h)
> /
> [switch_content_view.mm](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/switch_content_view.mm),
> [info_button_content_configuration.h](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/info_button_content_configuration.h)
> /
> [info_button_content_view.mm](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/info_button_content_view.mm),
> [activity_indicator_content_configuration.h](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/activity_indicator_content_configuration.h)
> /
> [activity_indicator_content_view.mm](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/activity_indicator_content_view.mm),
> [table_view_cells_constants.h](//src/ios/chrome/common/ui/table_view/table_view_cells_constants.h)
> / [.mm](//src/ios/chrome/common/ui/table_view/table_view_cells_constants.mm),
> [table_view_utils.mm](//src/ios/chrome/browser/shared/ui/table_view/table_view_utils.mm),
> [legacy_chrome_table_view_controller.mm](//src/ios/chrome/browser/shared/ui/table_view/legacy_chrome_table_view_controller.mm),
> [chrome_table_view_controller.mm](//src/ios/chrome/browser/shared/ui/table_view/chrome_table_view_controller.mm),
> [favicon_container_view.mm](//src/ios/chrome/common/ui/favicon/favicon_container_view.mm),
> [favicon_view.mm](//src/ios/chrome/common/ui/favicon/favicon_view.mm),
> [new_feature_badge_view.mm](//src/ios/chrome/browser/shared/ui/elements/new_feature_badge_view.mm),
> [price_notifications_price_chip_view.mm](//src/ios/chrome/browser/price_notifications/ui_bundled/cells/price_notifications_price_chip_view.mm),
> [table_view_identity_cell.mm](//src/ios/chrome/browser/authentication/ui_bundled/cells/table_view_identity_cell.mm),
> [symbol_configurations.mm](//src/ios/chrome/browser/shared/ui/symbols/symbol_configurations.mm),
> and
> [semantic_color_names.h](//src/ios/chrome/common/ui/colors/semantic_color_names.h)
> / [.mm](//src/ios/chrome/common/ui/colors/semantic_color_names.mm).

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes:

- **`List-item`** (`19602:62527`, component set): `Variant` (`Default` |
  `Swipe actions`), plus component properties `Leading` (boolean, default
  `false`), `Header` (boolean, default `false`), `Header content` (text),
  `Upper subhead` (boolean, default `false`), `Upper subhead content` (text),
  `Title` (boolean, default `true`), `Title content` (text), `Lower subhead`
  (boolean, default `false`), `Lower subheader content` (text), `Sublabel`
  (boolean, default `false`), `Sublabel content` (text), `Badge` (boolean,
  default `false`), `Price` (boolean, default `false`), `Trailing` (boolean,
  default `true`), `Trailing fade` (boolean, default `false`), `Separator`
  (boolean, default `true`), `Full bottom separator` (boolean, default `false`),
  and `Swiped state` (boolean, default `false`, `Swipe actions` variant only).
- **`List-Settings`** (`11469:62799`, standalone component): no variant axes;
  boolean properties `Button` (default `true`) × `Item 4` (default `false`) ×
  `Item 5` (default `false`) × `Item 6` (default `false`) (`Item 1`–`3` are
  always shown).
- **`Leading-list`** (`2416:3523`, standalone component): no variant axes;
  boolean slot toggles `Edit buttons` × `Image thumbnail` × `Icon` ×
  `Radio button` × `Circle letter` × `Big icon` × `List number`.
- **`.Trailing-list`** (`2416:2893`, component set): `Type` (`Default` |
  `Buttons` | `Counter` | `Icon` | `Switch` | `Spinner` | `Reveal` | `Stepper` |
  `Timestamp` | `Date and time` | `Pop-up button` | `Fade`), plus `Type=Default`
  boolean toggles `Detail` × `Safety` × `Star` × `Info` × `Radio button` ×
  `Chevron` × `Image` × `Grabber` × `Circle radio button`.
- **`Icon-container-list`** (`10094:24622`, component set): `Type` (`Letter` |
  `Default` | `NTP` | `Settings`) × `Size` (`30x30` | `36x36` | `48x48` |
  `64x64`) × `Setting Color` (`N/A` | `Grey` | `Yellow` | `Orange` | `Pink` |
  `Purple` | `Green` | `Blue` | `Red`), plus `Background` (boolean, default
  `true`), `Outline` (boolean, default `true`), and `Icon` (instance swap).
- **`Image-thumbnail`** (`2389:12397`, component set): `Type` (`Avatar large` |
  `Avatar medium` | `Avatar small` | `Square small` | `Image w/ bg` |
  `Square large` | `Credit card`), plus `Outline` (`Square small`) and
  `Outline card` (`Credit card`) booleans.
- **`.Profile-list-item`** (`4514:7558`, component set): `Type` (`Regular` |
  `Managed - Enterprise` | `Shared device` | `Kid - Managed`).
- **`.Swipe-actions`** (`19596:80727`, component set): `Variant` (`Text` |
  `Icon` | `Icon + Label`), plus `Action 1` × `Action 2` × `Action 3` booleans
  (`Icon` and `Icon + Label` variants).
- Supporting building-block sets: **`Safety`** (`2394:15253`): `State` (`Safe` |
  `Unsafe`); **`Circle-radio-button`** (`17211:47118`): `Status` (`Selected` |
  `Unselected`) + `Separator` boolean; **`.Decrement`** (`19570:20848`) &
  **`.Increment`** (`19570:20849`): `State` (`Default` | `Pressed` |
  `Disabled`).

| Feature / Variant                                                               | Figma Component                                                                                                                                  | Bling (iOS)                                                                                                                                                                                                                                                                              |
| :------------------------------------------------------------------------------ | :----------------------------------------------------------------------------------------------------------------------------------------------- | :--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Standard text row**                                                           | `List-item` (`Variant=Default`, `Title=true`)                                                                                                    | `TableViewCellContentConfiguration` (`title`) via `TableViewCell` / `LegacyTableViewCell`, or `TableViewTextItem`                                                                                                                                                                        |
| **Title + subtitle (+ 2nd subtitle)**                                           | `List-item` (`Header` / `Upper subhead` / `Title` / `Lower subhead` / `Sublabel`)                                                                | `TableViewCellContentConfiguration` (`title`, `subtitle`, `secondSubtitle`) wrapped by `TableViewDetailTextItem`, `TableViewDetailIconItem` (`UILayoutConstraintAxisVertical`), and `TableViewURLItem`; `TableViewTextItem.useHeadlineFont` applies `UIFontTextStyleHeadline`            |
| **Title + trailing detail text**                                                | `List-item` + `.Trailing-list` (`Type=Default`, `Detail=true`)                                                                                   | `TableViewCellContentConfiguration.trailingText` (75/25 horizontal split with `title` / `subtitle`) via `TableViewDetailIconItem` (`UILayoutConstraintAxisHorizontal`) or `TableViewMultiDetailTextItem`                                                                                 |
| **Leading colorful settings icon**                                              | `Leading-list` (`Icon=true`) → `Icon-container-list` (`Type=Settings`, `Size=30x30`, `Setting Color=*`)                                          | `ColorfulSymbolContentConfiguration` (`symbolImage`, `symbolBackgroundColor`, `symbolTintColor`) set as `leadingConfiguration` (used by `TableViewDetailIconItem`, `TableViewSwitchItem`, `TableViewInfoButtonItem`, `TableViewImageItem`)                                               |
| **Leading favicon / letter monogram**                                           | `Leading-list` (`Icon=true` / `Image thumbnail=true`) → `Icon-container-list` (`Type=Default\|Letter`) or `Image-thumbnail` (`Type=Image w/ bg`) | `FaviconContentConfiguration` (`FaviconContainerView` + `FaviconView` with image or monogram fallback + optional corner `badgeImage`), used by `TableViewURLItem`                                                                                                                        |
| **Leading image / avatar / card art**                                           | `Leading-list` (`Image thumbnail=true`, `Circle letter=true`, `Big icon=true`) → `Image-thumbnail`, `.Profile-letter`, `.Icon-circle`            | `ImageContentConfiguration` (`image`, `imageSize`, `imageCornerRadius`, `imageTintColor`) or `AITierAvatarContentConfiguration` (in `TableViewAccountItem`); no shared `.Profile-letter` or `.Icon-circle` configuration                                                                 |
| **Leading edit / selection control**                                            | `Leading-list` (`Edit buttons=true` or `Radio button=true`)                                                                                      | Native `UITableView` editing controls (`allowsMultipleSelectionDuringEditing` / `editingStyle`), or leading `SymbolCheckmark` via `ColorfulSymbolContentConfiguration` / `ImageContentConfiguration`                                                                                     |
| **Trailing disclosure chevron**                                                 | `.Trailing-list` (`Type=Default`, `Chevron=true`)                                                                                                | `UITableViewCellAccessoryDisclosureIndicator` (`TableViewItem.accessoryType`), or `TableViewDetailTextItem` (`TableViewDetailTextCellAccessorySymbolChevron` / `ExternalLink` in `cell.accessoryView`)                                                                                   |
| **Trailing checkmark / radio**                                                  | `.Trailing-list` (`Type=Default`, `Radio button=true` or `Circle radio button=true`)                                                             | `UITableViewCellAccessoryCheckmark` (`TableViewItem.accessoryType`), `TableViewTextItem.checked`, or specialized choice controls (`SnippetSearchEngineButton`)                                                                                                                           |
| **Trailing switch**                                                             | `.Trailing-list` (`Type=Switch`)                                                                                                                 | `SwitchContentConfiguration` (`SwitchContentView` wrapping `UISwitch`) as `trailingConfiguration`, wrapped by `TableViewSwitchItem`                                                                                                                                                      |
| **Trailing info button**                                                        | `.Trailing-list` (`Type=Default`, `Info=true`)                                                                                                   | `InfoButtonContentConfiguration` (`InfoButtonContentView` wrapping `UIButton` with `SymbolInfoCircle`) as `trailingConfiguration`, wrapped by `TableViewInfoButtonItem` (or UIKit `UITableViewCellAccessoryDetailButton`)                                                                |
| **Trailing loading spinner**                                                    | `.Trailing-list` (`Type=Spinner`)                                                                                                                | `ActivityIndicatorContentConfiguration` (`ActivityIndicatorCellContentView` wrapping `UIActivityIndicatorView`) as `trailingConfiguration`                                                                                                                                               |
| **Trailing icon / warning / image**                                             | `.Trailing-list` (`Type=Icon`, or `Type=Default` with `Safety` / `Star` / `Image`)                                                               | `ImageContentConfiguration` as `trailingConfiguration` (e.g., `TableViewDetailIconItem` `BadgeType::kWarning`, `TableViewAccountItem` `kError` / `kManaged`); no dedicated `Safety` or `Star` sub-component                                                                              |
| **Trailing reorder grabber**                                                    | `.Trailing-list` (`Type=Default`, `Grabber=true`) → `.Grabber`                                                                                   | Native `UITableView` reorder control when `tableView:canMoveRowAtIndexPath:` returns `YES` in editing mode (used only in Bookmarks Home and Language Settings)                                                                                                                           |
| **Trailing button / action row**                                                | `.Trailing-list` (`Type=Buttons`)                                                                                                                | No built-in trailing `UIButton` configuration for `TableViewCellContentConfiguration`; full-row button items use `TableViewTextButtonItem` / `TableViewTextButtonCell`                                                                                                                   |
| **Trailing counter / reveal / stepper / timestamp / date-time / pop-up / fade** | `.Trailing-list` (`Type=Counter \| Reveal \| Stepper \| Timestamp \| Date and time \| Pop-up button \| Fade`)                                    | No shared `ChromeContentConfiguration` equivalents: password masking uses `TableViewTextItem.masked` (`kMaskedPassword`), date pickers use feature-specific `UIDatePicker` table cells (`ReminderNotificationsDatePickerTableView`), and `UIStepper` is unused in production table cells |
| **Inline "New" badge & status badges**                                          | `List-item` (`Badge=true` — blue `seal.fill` `"N"` badge)                                                                                        | `TableViewDetailIconItem.badgeType`: `BadgeType::kNew` (`NewFeatureBadgeView` rendered as inline `NSTextAttachment`), plus code-only `BadgeType::kNotificationDot` (blue dot) and `BadgeType::kWarning` (trailing yellow alert)                                                          |
| **Inline price drop chip**                                                      | `List-item` (`Price=true`) → `.Price`                                                                                                            | `PriceNotificationsPriceChipView` inside feature-specific `PriceNotificationsTableViewItem` (not supported in `TableViewCellContentConfiguration`)                                                                                                                                       |
| **Swipe actions**                                                               | `List-item` (`Variant=Swipe actions`, `Swiped state`) + `.Swipe-actions` (`Text` \| `Icon` \| `Icon + Label`)                                    | Native UIKit `UISwipeActionsConfiguration` / `UIContextualAction` via `tableView:trailingSwipeActionsConfigurationForRowAtIndexPath:` (e.g., Bookmarks Home, Download List; `leadingSwipeActionsConfigurationForRowAtIndexPath:` is unused)                                              |
| **Account / profile row**                                                       | `.Profile-list-item` (`Type=Regular \| Managed - Enterprise \| Shared device \| Kid - Managed`)                                                  | `TableViewAccountItem` (`AITierAvatarContentConfiguration` + `TableViewCellContentConfiguration`, `TableViewAccountDetailImage::kNone \| kError \| kManaged \| kAITierRing`) and `TableViewIdentityCell`                                                                                 |
| **Numbered settings instruction list**                                          | `List-Settings` (header + 3–6 numbered `List-item` rows + primary CTA button)                                                                    | `InstructionView` (`InstructionViewStyleDefault` / `InstructionViewStyleGrayscale`, numbered circular badges or 30pt icons) embedded in bottom sheets/promos (`DefaultBrowserInstructionsViewController`, `InstructionsBottomSheetViewController`)                                       |
| **Inset vs. full-width separator**                                              | `List-item` (`Separator=true` inset to text column; `Full bottom separator=true`)                                                                | `TableViewCellContentConfiguration.separatorInsets` automatically insets to `16pt` (no leading) or `16 + 14 + leadingWidth` (with leading / `reservesLeadingSpace`); `LegacyTableViewCell.useCustomSeparator` draws a `0.5pt` hairline at `16pt` inset                                   |
| **Disabled text / non-tappable state**                                          | *(Not modeled on `List-item`)*                                                                                                                   | `TableViewCellContentConfiguration.textDisabled = YES`, `TableViewTextItem.enabled = NO`, `TableViewAccountModeNonTappable` (`selectionStyle = UITableViewCellSelectionStyleNone`)                                                                                                       |
| **Leading space alignment reservation**                                         | *(Not modeled)*                                                                                                                                  | `TableViewCellContentConfiguration.reservesLeadingSpace = YES` (reserves `30pt` + `14pt` gap so text aligns with sibling icon rows)                                                                                                                                                      |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

Values verified in code are marked ✓ (match) or ⚠ (mismatch). Colors are listed
as `light / dark` from `Assets.xcassets`.

| Design Attribute                             | Figma Design Token                                                                                                                                                                                                                                                                                                                                                                                                          | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                        |
| :------------------------------------------- | :-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Cell Surface Background**                  | `bling/sys/background/grouped/secondary` (`#ffffff` light)                                                                                                                                                                                                                                                                                                                                                                  | `kGroupedSecondaryBackgroundColor` (`#ffffff` / `#353739`) set in `TableViewItem configureCell:`; table background `kGroupedPrimaryBackgroundColor` (`#f1f3f4` / `#202124`) ✓                                                                                                                                                                                                                      |
| **Cell Highlight / Selected Fill**           | `List-item` (`Variant=Swipe actions`, `Swiped state=true`): `bling/sys/background/color/grey/300` (`#e5e5ea`, `999px` pill)                                                                                                                                                                                                                                                                                                 | Native `UITableViewCellSelectionStyleDefault` / `kTableViewRowHighlightColor` (`#f1f3f4` / `#ffffff` @ 5% alpha)                                                                                                                                                                                                                                                                                   |
| **Minimum Row Height**                       | `52px` (`min-h-[52px]` on `List-item`)                                                                                                                                                                                                                                                                                                                                                                                      | `kChromeTableViewCellHeight = 52.0` pt (`table_view_cells_constants.mm`) ✓                                                                                                                                                                                                                                                                                                                         |
| **Horizontal Outer Padding**                 | Leading `bling/shape/spacing/16` (`16px`); trailing `bling/shape/spacing/16` (`16px`) inside `.Trailing-list`                                                                                                                                                                                                                                                                                                               | Leading `kTableViewHorizontalSpacing = 16.0` pt ✓; trailing `kTableViewHorizontalSpacing = 16.0` pt (no accessory) ✓, or `kTrailingMarginWithAccessory = 8` pt when `hasAccessoryView == YES`                                                                                                                                                                                                      |
| **Vertical Content Padding**                 | Hardcoded `py-[15px]` on `List-item` `Content-block` (`bling/shape/spacing/15` in `List-Settings` items 1–3 & `.Profile-list-item`)                                                                                                                                                                                                                                                                                         | `kTableViewTwoLabelsCellVerticalSpacing = 11.0` pt top & bottom (`2 * 11pt` minimum clearance around `_mainStack` in `TableViewCellContentView`) ⚠                                                                                                                                                                                                                                                 |
| **Leading-to-Text Gap**                      | `bling/shape/spacing/16` (`16px`)                                                                                                                                                                                                                                                                                                                                                                                           | `kTableViewImagePadding = 14` pt (`_mainStack setCustomSpacing:afterView:`) ⚠                                                                                                                                                                                                                                                                                                                      |
| **Text-to-Trailing-View Gap**                | `bling/shape/spacing/8` (`8px` between `Content-block` and `Trailing Elements`, and inside `.Trailing-list` `Type=Default`)                                                                                                                                                                                                                                                                                                 | `kLabelHorizontalSpacing = 8` pt between title/subtitle and trailing label ✓; `kTableViewHorizontalSpacing = 16` pt between `_allTextStack` and `_trailingContentViewContainer` ⚠                                                                                                                                                                                                                  |
| **Vertical Label Stack Spacing**             | `bling/shape/spacing/4` (`4px` between text lines; `bling/shape/spacing/6` `6px` above `.Price` or beside `Badge`)                                                                                                                                                                                                                                                                                                          | `kLabelVerticalSpacing = 2` pt between `_title`, `_subtitle`, and `_secondSubtitle` in `TableViewCellContentViewLabelContainer` ⚠                                                                                                                                                                                                                                                                  |
| **Separator Color, Thickness & Inset**       | `Separator`: `1px` (`min-h-[0.5px]`), `bling/sys/outline/separator-vibrant` (`#e6e6e6`); inset to text column (or `12px` left padding on `Full bottom separator`)                                                                                                                                                                                                                                                           | System `UITableView` separator or `LegacyTableViewCell._customSeparator`: `kSeparatorColor` (`#e8eaec` / `#474c50`) ⚠, `0.5pt` aligned to lower pixel; inset `16pt` (text-only) or `16 + 14 + leadingWidth` (`60pt` for 30pt icon) ✓                                                                                                                                                               |
| **Title Typography & Color**                 | `Body/Large (Regular)`: `SF Pro` Regular (`400`), `17px` / `22px`, `-0.43px` tracking; `bling/sys/text/primary` (`#000000`)                                                                                                                                                                                                                                                                                                 | `UIFontTextStyleBody` (`17pt` Regular default, Dynamic Type scaled) ✓; `kTextPrimaryColor` (`#000000` / `#ffffff`) ✓                                                                                                                                                                                                                                                                               |
| **Header / Bold Title Typography**           | `Headline/Headline (Semibold)`: `SF Pro` Semibold (`590`), `17px` / `22px`, `-0.4px` tracking; `bling/sys/text/primary` (`#000000`)                                                                                                                                                                                                                                                                                         | `TableViewTextItem.useHeadlineFont`: `UIFontTextStyleHeadline` (`17pt` Semibold default, Dynamic Type scaled) ✓; `kTextPrimaryColor` ✓ *(not a separate slot on `TableViewCellContentConfiguration`)*                                                                                                                                                                                              |
| **Upper / Lower Subhead Typography & Color** | `Subhead` Regular (`400`), `15px` / `20px`, `-0.33px` tracking; `bling/sys/text/secondary` (`#0d0d0fa8`)                                                                                                                                                                                                                                                                                                                    | *(Not separately styled)* — `TableViewCellContentView` renders both `_subtitle` and `_secondSubtitle` at `UIFontTextStyleFootnote` (`13pt`) ⚠                                                                                                                                                                                                                                                      |
| **Sublabel / Subtitle Typography & Color**   | `Footnote/Footnote (Regular)`: `SF Pro` Regular (`400`), `13px` / `18px`, `-0.08px` tracking; `bling/sys/text/secondary` (`#0d0d0fa8`)                                                                                                                                                                                                                                                                                      | `UIFontTextStyleFootnote` (`13pt` Regular default, Dynamic Type scaled) ✓; `kTextSecondaryColor` (`#0d0d0f` @ `0.66` / `#ebebf5` @ `0.60`) ✓                                                                                                                                                                                                                                                       |
| **Trailing Detail Typography & Color**       | `Body/Large (Regular)` (`17px` / `22px`, right-aligned); `bling/sys/text/secondary` (`#0d0d0fa8`)                                                                                                                                                                                                                                                                                                                           | `UIFontTextStyleBody` (`17pt` Regular, right-aligned in LTR / natural in accessibility sizes) ✓; `kTextSecondaryColor` ✓                                                                                                                                                                                                                                                                           |
| **Disclosure Chevron**                       | `Symbols/Extra Small (Semibold)`: `14px` Semibold (`590`) in `24×24px` box, `bling/sys/text/quaternary` (`#3c3c433d`, ~24% alpha)                                                                                                                                                                                                                                                                                           | System `UITableViewCellAccessoryDisclosureIndicator`; or `TableViewDetailTextItem` `SymbolChevronForward` at `kSymbolAccessoryPointSize = 18` pt ⚠ tinted `kTextQuaternaryColor` (`#3c3c43` @ `0.30` / `#83838e` @ `0.60`) ⚠                                                                                                                                                                       |
| **Colorful Icon Container (Settings)**       | `Icon-container-list` (`Type=Settings`): `30×30px` (`bling/shape/corner-radius/7` `7px`, `19px` Medium white symbol), plus `48×48px` (`11px` radius, `26px` symbol) & `64×64px` (`14px` radius, `40px` symbol); colors `yellow/500` (`#fbbc04`), `orange/500` (`#fa7b17`), `pink/500` (`#f439a0`), `purple/500` (`#a142f4`), `green/500` (`#34a853`), `blue/500` (`#4285f4`), `grey/500` (`#9aa0a6`), `red/500` (`#ea4335`) | `ColorfulSymbolContentView`: fixed `30×30pt` (`kTableViewIconImageSize = 30`) ✓, `kSymbolContainerCornerRadius = 7` pt ✓, `kSymbolPointSize = 18` pt Medium ⚠ (Figma `19px`); semantic palette matches `kYellow500Color`, `kOrange500Color`, `kPink500Color`, `kPurple500Color`, `kGreen500Color`, `kBlue500Color`, `kGrey500Color`, `kRed500Color` ✓ (no 48pt/64pt built-in variants ⚠)           |
| **Favicon / Default Icon Container**         | `Icon-container-list` (`Type=Default` `30×30px`, `Type=NTP` `36×36px`, `7px` radius, `1px` `grouped/tertiary` `#e8eaed` border); `Image-thumbnail` (`Type=Image w/ bg`: `30×30px`, `6px` radius, `grouped/primary` `#f1f3f4` bg, `16×16px` inner image w/ `4px` radius); `Type=Letter` (`14px` Semibold `SF Pro Text`)                                                                                                      | `FaviconContainerView` (`30×30pt`, `7pt` radius ✓, `kSecondaryBackgroundColor` light `#f1f3f4` / `kPrimaryBackgroundColor` dark `#202124`, no border ⚠) containing `16×16pt` `FaviconView` (`kDefaultCornerRadius = 3` pt ⚠; monogram fallback `12pt` bold system font ⚠)                                                                                                                          |
| **Avatar / Thumbnail Sizes**                 | `Image-thumbnail`: `Avatar small` `30px`, `Avatar medium` `40px` (used in `.Profile-list-item`), `Avatar large` `44px`; `Square small` `30px` (`6px` radius, `0.5px` border), `Square large` `64px` (`6px` radius); `Credit card` `40×24px` (`2px` radius, `1px` border)                                                                                                                                                    | `TableViewAccountItem` uses `kTableViewIconImageSize = 30` pt diameter (`AITierAvatarContentConfiguration`) ⚠ (vs. Figma `.Profile-list-item` `40px`); arbitrary sizes supported via `ImageContentConfiguration.imageSize` & `imageCornerRadius`                                                                                                                                                   |
| **Trailing Info Button**                     | `info.circle`: `Symbols/Medium (Medium)` `22px` in `24×24px` box, `bling/sys/background/iOS-system/blue-2` (`#0088ff`)                                                                                                                                                                                                                                                                                                      | `InfoButtonContentView`: `SymbolInfoCircle` at `kInfoSymbolSize = 22` pt ✓ in `27×27pt` container (`kButtonSize = 27`) ⚠, tinted `kBlueColor` (`#1a73e8` / `#8ab4f8`) ⚠                                                                                                                                                                                                                            |
| **Trailing Switch**                          | `Switch` (`64×28px`, `999px` pill, `bling/sys/background/iOS-system/blue-2` `#0088ff`, white `39×24px` knob)                                                                                                                                                                                                                                                                                                                | System `UISwitch` inside `SwitchContentView` (native iOS 26 Liquid Glass / iOS 17–18 system geometry and window tint `kBlueColor` `#1a73e8` / `#8ab4f8`)                                                                                                                                                                                                                                           |
| **Trailing Spinner**                         | `Spinner`: `30×30px`, `bling/sys/text/tertiary` (`#3c3c4399`)                                                                                                                                                                                                                                                                                                                                                               | `ActivityIndicatorContentConfiguration`: `30×30pt` (`kViewSize = 30`) ✓ container hosting `UIActivityIndicatorViewStyleMedium` (system color unless overridden)                                                                                                                                                                                                                                    |
| **"New" IPH Badge**                          | `20×20px` `seal.fill` (`18px`, `bling/sys/background/color/blue/600` `#1a73e8`) + `"N"` (`SF Pro Rounded` Black, `12px`, `bling/sys/text/primary-inverse` `#ffffff`)                                                                                                                                                                                                                                                        | `NewFeatureBadgeView` (`TableViewDetailIconItem` `BadgeType::kNew`): `20×20pt` (`kNewIPHBadgeSize = 20`) ✓ `SymbolSealFill` in `kBlue600Color` (`#1a73e8` / `#8ab4f8`) ✓ + `"N"` (`10pt` Heavy Rounded ⚠, `kPrimaryBackgroundColor`)                                                                                                                                                               |
| **Price Drop Chip (`.Price`)**               | Pill (`999px` radius), `bling/sys/background/color/green/100` (`#ceead6`), `px: 8px`, `py: 2px`, `gap: 4px`; `13/18px` Medium, current `bling/sys/action/price` (`#137333`), previous `bling/sys/text/secondary`                                                                                                                                                                                                            | `PriceNotificationsPriceChipView`: pill (`height / 2`) ✓, `kGreen100Color` (`#ceead6` / `#137333`) ✓, `8pt` horizontal / `2pt` vertical / `4pt` gap ✓; `UIFontTextStyleFootnote` Bold (`currentPrice`, `kGreen800Color` `#137333` / `#ceead6`) ⚠ + Regular (`previousPrice`, `kTextSecondaryColor`) ⚠                                                                                              |
| **Swipe Action Tiles (`.Swipe-actions`)**    | `Text`: `bling/sys/background/iOS-system/red` (`#ff383c`), `16px` radius, `px: 12px`, `py: 17px`, `12px` Caption (`13px` Footnote inside `List-item`); `Icon`: `52×52px` circle (`22px` Medium white icon); `Icon + Label`: `50×50px` circle + `15/20px` label; fills red `#ff383c`, orange `#ff9500`, grey `#9aa0a6`                                                                                                       | System-rendered by UIKit `UISwipeActionsConfiguration` / `UIContextualAction` (destructive red or custom `backgroundColor` / `image` / `title`; iOS 26+ renders rounded/pill swipe buttons automatically)                                                                                                                                                                                          |
| **Instruction List (`List-Settings`)**       | Container `12px` radius; rows `min-h: 52px`, `py: 15px`, `pl: 16px`, `gap: 16px`, `background/default/secondary` (`#f1f3f4`); `Body/Large` `17/22px` (`kTextPrimaryColor` `#000000`); `20×20px` white circle in `30px` box with `13px` Semibold `action/secondary` (`#1a73e8`) number                                                                                                                                       | `InstructionView`: `12pt` radius ✓, `kSecondaryBackgroundColor` (`#f1f3f4` / `#353739`) ✓; rows `min-h: 44pt` ⚠, `py: 9pt` ⚠, `pl: 15pt` ⚠, `gap: 14pt` ⚠; `UIFontTextStyleSubheadline` (`15pt` w/ bold spans) ⚠ in `kGrey800Color` (`#3c4043` / `#f1f3f4`) ⚠; `20×20pt` circle in `30pt` box ✓ with `Footnote` Bold `kBlueColor` (`#1a73e8`) ✓; `0.5pt` `kGrey300Color` separator at `60pt` inset |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. Compositional `UIContentConfiguration` + legacy cell migration vs. monolithic Figma component

- **Figma**: Models a single `List-item` main component (`19602:62527`) with
  nested `Leading-list` and `.Trailing-list` building blocks that toggle every
  possible slot inside one row template.
- **Bling**: List items are mid-migration across two layers:
  - **Modern configuration layer**: `TableViewCellContentConfiguration` and
    `TableViewCellContentView` compose arbitrary leading and trailing
    `ChromeContentConfiguration` sub-views
    (`ColorfulSymbolContentConfiguration`, `ImageContentConfiguration`,
    `FaviconContentConfiguration`, `SwitchContentConfiguration`,
    `InfoButtonContentConfiguration`, `ActivityIndicatorContentConfiguration`)
    inside `TableViewCell`.
  - **Legacy `TableViewItem` wrapper layer**: Shared item classes
    (`TableViewDetailIconItem`, `TableViewDetailTextItem`, `TableViewTextItem`,
    `TableViewURLItem`, `TableViewSwitchItem`, `TableViewInfoButtonItem`,
    `TableViewImageItem`, `TableViewMultiDetailTextItem`,
    `TableViewAccountItem`) still dequeue `LegacyTableViewCell` (marked
    `TODO(crbug.com/443034511)` for removal) while delegating rendering to
    `TableViewCellContentConfiguration`. Some specialized rows
    (`TableViewTextButtonCell`, `TableViewIdentityCell`,
    `PriceNotificationsTableViewItem`) bypass
    `TableViewCellContentConfiguration` entirely.

### 2. Incomplete trailing-slot parity with `.Trailing-list`

- **Figma**: `.Trailing-list` defines 12 distinct `Type` variants (`Default`,
  `Buttons`, `Counter`, `Icon`, `Switch`, `Spinner`, `Reveal`, `Stepper`,
  `Timestamp`, `Date and time`, `Pop-up button`, `Fade`) plus 9 combinable
  toggles on `Type=Default` (`Detail`, `Safety`, `Star`, `Info`, `Radio button`,
  `Chevron`, `Image`, `Grabber`, `Circle radio button`).
- **Bling**: Shared `TableViewCellContentConfiguration` natively supports only
  `trailingText`, `SwitchContentConfiguration`,
  `InfoButtonContentConfiguration`, `ActivityIndicatorContentConfiguration`,
  `ImageContentConfiguration`, and UIKit cell accessories (`accessoryType` /
  `accessoryView`). Several Figma trailing types have no shared Bling content
  configuration:
  - **`Counter` (red pill badge)**, **`Star`**, **`Fade` gradient**, and
    **`Pop-up button`**: no shared table-cell configuration exists.
  - **`Stepper`**: `UIStepper` is used only in an internal AI prototyping
    header, not in production list items.
  - **`Date and time`**: implemented via feature-specific `UIDatePicker` table
    cells (e.g., Reminder Notifications), not a shared trailing configuration.
  - **`Reveal` (password dots + eye icon)** and **`Timestamp`**: handled ad hoc
    per feature (`TableViewTextItem.masked` renders `kMaskedPassword` in the
    title slot without an inline reveal toggle).
  - **`Buttons`**: Bling renders standalone full-row button cells
    (`TableViewTextButtonItem`) rather than inline trailing text buttons inside
    a standard list row.

### 3. Five-slot Figma text hierarchy vs. three-label Bling text stack

- **Figma**: `List-item` supports up to five stacked text lines—`Header` (`17px`
  Semibold), `Upper subhead` (`15px` Regular), `Title` (`17px` Regular),
  `Lower subhead` (`15px` Regular), and `Sublabel` (`13px` Regular)—plus an
  inline `Badge` and `.Price` chip.
- **Bling**: `TableViewCellContentView` provides a fixed 3-label vertical stack
  (`_title` in `UIFontTextStyleBody` `17pt`, `_subtitle` in
  `UIFontTextStyleFootnote` `13pt`, and `_secondSubtitle` in
  `UIFontTextStyleFootnote` `13pt`). There is no `UIFontTextStyleSubheadline`
  (`15pt`) slot, no upper-subhead slot above the title, and no built-in
  `Headline` (`17pt` Semibold) slot except by passing an `NSAttributedString`
  (`TableViewTextItem.useHeadlineFont`). Furthermore, `secondSubtitle` has no
  `secondSubtitleColor` or `attributedSecondSubtitle` property and does not
  respect `textDisabled` (`_secondSubtitle.enabled` is never updated in
  `applyConfiguration`).

### 4. Leading container size & avatar divergence

- **Figma**: `Icon-container-list` defines four container sizes (`30×30px`,
  `36×36px` for NTP, `48×48px`, `64×64px`), and `.Profile-list-item` uses a
  `40×40px` (`Avatar medium`) circular avatar (or `.Profile-letter` monogram).
- **Bling**: `ColorfulSymbolContentView` and `FaviconContainerView` are
  hardcoded to `30×30pt` (`kTableViewIconImageSize = 30`).
  `TableViewAccountItem` likewise passes `diameter:kTableViewIconImageSize`
  (`30pt`) to `AITierAvatarContentConfiguration` rather than `40pt` (while
  `TableViewIdentityCell` renders a separate custom `IdentityView`). Callers
  needing `48pt` or `64pt` containers must use raw `ImageContentConfiguration`
  or custom cell subclasses.

### 5. `List-Settings` vs. `InstructionView` structural & typographic mismatch

- **Figma**: `List-Settings` (`11469:62799`) composes actual `List-item`
  instances (`52px` min height, `17px` `Body/Large` text in `kTextPrimaryColor`
  `#000000`, `15px` vertical padding, `16px` leading/gap) inside a `12px`-radius
  card beneath a `Title 2` header and above a primary Liquid Glass button.
- **Bling**: `InstructionView` (`ios/chrome/common/ui/instruction_view/`) is a
  standalone `UIStackView` (not a `UITableView` or `TableViewCellContentView`)
  using noticeably more compact metrics: `44pt` minimum row height, `9pt`
  vertical padding, `15pt` leading margin, `14pt` icon-to-text gap, and smaller
  muted `UIFontTextStyleSubheadline` (`15pt`) text in `kGrey800Color` (`#3c4043`
  light / `#f1f3f4` dark).

### 6. System-delegated swipe actions, edit controls, and reorder grabbers

- **Figma**: Explicitly models `.Swipe-actions` (`Text`, `Icon`, and
  `Icon + Label` pills/circles), `Edit-buttons` in `Leading-list`, and
  `.Grabber` in `.Trailing-list`.
- **Bling**: Delegates all three to native UIKit `UITableView` APIs:
  `trailingSwipeActionsConfigurationForRowAtIndexPath:` (used in only a handful
  of screens such as Bookmarks Home and Download List; leading swipe actions are
  unused across `ios/chrome/`), standard `UITableView` editing mode controls,
  and `tableView:canMoveRowAtIndexPath:` (used only in Bookmarks Home and
  Language Settings). Appearance therefore tracks the OS version automatically
  rather than Figma's custom pill/circle geometry.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. Spacing, padding, and sizing discrepancies

- **Vertical row padding**: `TableViewCellContentView` applies `11pt` top and
  bottom minimum clearance (`kTableViewTwoLabelsCellVerticalSpacing = 11.0`),
  whereas Figma `List-item` uses `15px` top/bottom padding (`4px` difference on
  multi-line rows).
- **Leading-to-text gap**: Bling uses `kTableViewImagePadding = 14` pt versus
  Figma's `16px` (`bling/shape/spacing/16`).
- **Text-to-trailing-view gap**: Bling's `_mainStack` sets `16pt`
  (`kTableViewHorizontalSpacing`) between the text stack and
  `_trailingContentViewContainer`, whereas Figma separates `Content-block` and
  `Trailing Elements` by `8px` (`bling/shape/spacing/8`).
- **Label stack spacing**: Bling separates `title`, `subtitle`, and
  `secondSubtitle` by `kLabelVerticalSpacing = 2` pt versus Figma's `4px`
  (`bling/shape/spacing/4`).
- **Symbol & badge sizing**:
  - `ColorfulSymbolContentView` renders symbols at `18pt` (`kSymbolPointSize`)
    vs. Figma's `19px` (`Symbols/Small (Medium)`).
  - `TableViewDetailTextItem` renders `SymbolChevronForward` /
    `SymbolExternalLink` at `kSymbolAccessoryPointSize = 18` pt vs. Figma's
    `14px` chevron (`Symbols/Extra Small (Semibold)`).
  - `InfoButtonContentView` sizes its container at `27×27pt` vs. Figma's
    `24×24px`.
  - `NewFeatureBadgeView` uses `10pt` Heavy Rounded font for `"N"` inside
    `TableViewDetailIconItem` vs. Figma's `12px` Black Rounded.
  - `FaviconView` uses `3pt` inner corner radius and `12pt` bold monogram font
    vs. Figma's `4px` (`Image w/ bg`) and `14px` Semibold (`Type=Letter`).

### 2. Color & token divergences

- **Interactive blue**: Figma uses Apple iOS 26 system blue
  (`bling/sys/background/iOS-system/blue` / `blue-2` `#0088ff`, `blue-3`
  `#0077f7`) for switches, info buttons, checkmarks, trailing icons, and
  buttons; Bling uses Chrome brand blue `kBlueColor` (`#1a73e8` light /
  `#8ab4f8` dark).
- **Destructive red & safety green**: Figma uses iOS system red (`#ff383c`) and
  green (`#34c759`); Bling uses Chrome semantic `kRedColor` (`#d93025` /
  `#f28b82`), `kRed500Color` (`#ea4335` / `#ee675c`), and `kGreenColor`
  (`#168037` / `#5bb974`).
- **Quaternary accessory & separator tones**: Bling's `kTextQuaternaryColor`
  uses `0.30` alpha in Light (`#3c3c43` @ 30%) vs. Figma's `#3c3c433d` (~24%);
  Bling's `kSeparatorColor` is `#e8eaec` (opaque) vs. Figma's
  `bling/sys/outline/separator-vibrant` (`#e6e6e6`).
- **Favicon container border**: Figma `Icon-container-list` (`Type=Default` /
  `Letter` / `NTP`) draws a `1px` `bling/sys/background/grouped/tertiary`
  (`#e8eaed`) border around a white background; `FaviconContainerView` draws no
  border and uses `kSecondaryBackgroundColor` (`#f1f3f4`) in Light mode and
  `kPrimaryBackgroundColor` (`#202124`) in Dark mode.

### 3. Missing states and features in Figma

- **Disabled row state**: `TableViewCellContentConfiguration.textDisabled`,
  `TableViewSwitchItem.enabled = NO`, and `TableViewTextItem.enabled = NO` have
  no disabled visual state on Figma `List-item`.
- **Pressed / tapped highlight state**: Standard row press feedback
  (`UITableViewCellSelectionStyleDefault` / `kTableViewRowHighlightColor`) is
  not modeled on `List-item` (`Variant=Default`).
- **Dynamic Type accessibility reflow**: At accessibility content size
  categories (`AX1`–`AX5`), `TableViewCellContentView` reflows `_mainStack` and
  `_allTextStack` vertically with unlimited lines and switches
  `ChromeTableViewStyle()` from `UITableViewStyleInsetGrouped` to
  `UITableViewStyleGrouped` on iPhone; Figma models only default horizontal
  layout.
- **Leading alignment reservation (`reservesLeadingSpace`)**: Supported by
  `TableViewCellContentConfiguration`, `TableViewDetailIconItem`, and
  `TableViewTextItem` to keep titles aligned in mixed icon/text lists; not
  modeled in Figma.
- **Code-only badges & overlays**: `BadgeType::kNotificationDot` (10pt blue
  dot), `BadgeType::kWarning` (22pt yellow trailing alert),
  `FaviconContentConfiguration.badgeImage` (top-trailing overlay badge on a
  favicon), and `AITierAvatarContentConfiguration` AI tier ring are not modeled
  in Figma.

### 4. Figma authoring inconsistencies & token hygiene

- **Broken border radius on `Icon-container-list` (`64x64`)**: In
  `Type=Default, Size=64x64, Setting Color=N/A` (`11176:26745`), the `Bg` layer
  uses `bling/shape/corner-radius/14` (`14px`) while its `Outline` layer binds
  `bling/shape/corner-radius/7` (`7px`), causing mismatched corner curves.
- **Inconsistent styling across `List-Settings` items 1–3 vs. 4–6**: Items 1–3
  use `bling/sys/background/default/secondary`, `bling/shape/spacing/15`
  padding, white number circles (`background/default/primary`), and bolded
  action spans, whereas hidden optional items 4–6 switch to
  `bling/sys/background/grouped/primary`, hardcoded `py-[15px]`, blue-50 number
  circles (`bling/sys/background/color/blue/50` `#e8f0fe`), plain non-bold text,
  and hardcoded `10px` bottom corner radii.
- **Hardcoded spacing & typography**: `List-item` `Content-block` hardcodes
  `py-[15px]` instead of binding `bling/shape/spacing/15`; `.Swipe-actions`
  `Variant=Icon + Label` hardcodes `SF Pro Medium 15/20` on action labels and
  binds legacy `--grays/white` on `Action-3` versus `bling/ref/color/iOS/white`
  on `Action-1` and `Action-2`.
- **Swipe text font-size mismatch**: Standalone `.Swipe-actions` (`Variant=Text`
  `20456:46100`) styles `"Delete"` at `Caption/Caption 1` (`12/16px`), whereas
  the instance embedded in `List-item` (`Variant=Swipe actions` `19602:62528`)
  overrides it to `Footnote/Footnote` (`13/18px`).
- **Reference tokens & misnamed font token**: `.Icon-circle` binds reference
  token `bling/ref/color/static/blue/600` (`#1a73e8`), `.Trailing-list`
  `Type=Counter` binds `bling/ref/color/static/grey/white`, and `Leading-list`
  `Edit-buttons` (`11px` minus symbol) binds a misnamed token
  `bling/font/font-size/symbols/symbols-extra-extra-large-regular` (`11px`).

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- **Optimize for single-column scanning**: Present list items in one continuous
  vertical column with clear visual hierarchy so users can quickly scan titles,
  secondary metadata, and status values without horizontal eye-jumping.
- **Pair primary and supplemental actions intentionally**: Keep the primary
  action mapped to tapping the row itself (navigation, selection, or activation)
  and reserve trailing controls (switches, info buttons, disclosure indicators)
  for clearly delineated supplemental actions. Avoid stacking multiple competing
  interactive controls in the same row.
- **Keep text hierarchy concise**: Use a single primary title for simple
  navigation or selection rows; add a concise subtitle or trailing detail value
  only when it adds essential disambiguation or state (such as a current setting
  value, domain name, or account email). Avoid mixing more than three lines of
  stacked metadata in a standard row.
- **Align leading columns consistently within a section**: When most rows in a
  grouped section display leading icons, reserve equivalent leading space on
  icon-less sibling rows (or omit icons consistently across the entire section)
  so titles form a clean vertical axis.
- **Adapt gracefully to large screens (iPad)**: On wide iPad layouts, avoid
  stretching list content excessively across the full viewport—use inset grouped
  margins or multi-column / split-view layouts, and let users resize columns
  where tabular data widths vary.
- **Use numbered instruction lists for non-interactive walkthroughs**: Present
  step-by-step system guidance (such as changing the default browser in iOS
  Settings) as a grouped card of numbered steps paired with a single primary
  call-to-action button below, rather than styling static instructions like
  tappable navigation rows.
- **Reserve swipe actions and editing mode for list management**: Expose
  trailing swipe actions (such as deleting a bookmark or download) and reorder
  grabbers only on user-managed collections, and keep destructive swipe actions
  in red at the trailing edge to prevent accidental activation.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **Standard cell reuse & configuration**: Prefer
  `TableViewCellContentConfiguration` with `TableViewCell` (registered via
  `+registerCellForTableView:` and dequeued via `+dequeueTableViewCell:`) for
  new list surfaces rather than adding new `LegacyTableViewCell` subclasses. Use
  `ChromeTableViewStyle()` so tables render as `UITableViewStyleInsetGrouped` by
  default and automatically fall back to `UITableViewStyleGrouped` on iPhone
  when an accessibility text size is active.
- **VoiceOver aggregation & activation points**:
  - `TableViewCell` automatically forwards `accessibilityLabel` (comma-joined
    `title`, `subtitle`, `secondSubtitle` or `customAccessibilityLabel`),
    `accessibilityValue` (`trailingText` plus leading/trailing configuration
    values), `accessibilityHint`, and `accessibilityUserInputLabels` (for Voice
    Control) from `TableViewCellContentConfiguration`.
  - Interactive trailing controls (`SwitchContentView` and
    `InfoButtonContentView` when `selectedForVoiceOver == YES`) return `YES`
    from `-hasCustomAccessibilityActivationPoint` so VoiceOver double-tap
    activates the switch or info button directly; when `selectedForVoiceOver` is
    `NO`, `InfoButtonContentView` exposes a `UIAccessibilityCustomAction`
    instead.
  - Note a known code defect in `TableViewCellContentView`
    (`table_view_cell_content_view.mm`): `-accessibilityCustomActions` calls
    `[actions arrayByAddingObjectsFromArray:_leadingContentView.accessibilityCustomActions]`
    without assigning the result, so custom actions from leading views are
    currently dropped; place interactive custom actions in the trailing slot or
    fix the call to `addObjectsFromArray:`.
  - `InstructionView` intentionally omits `UIAccessibilityTraitButton` on
    instruction rows because steps are informational rather than tappable, and
    groups each bullet and label via `line.accessibilityElements`.
- **Dynamic Type reflow**: `TableViewCellContentView` observes
  `UITraitPreferredContentSizeCategory` and switches from a horizontal 75/25
  title-to-trailing layout to a vertical, leading-aligned stack with
  `numberOfLines = 0` whenever
  `UIContentSizeCategoryIsAccessibilityCategory(...)` is `YES`. Always use
  `preferredFontForTextStyle:` with `adjustsFontForContentSizeCategory = YES`
  for any custom cell labels.
- **Touch exclusivity & iPadOS pointer / keyboard support**:
  `LegacyChromeTableViewController` sets `exclusiveTouch = YES` on dequeued
  cells to prevent simultaneous multi-tap coordinator launches. Native
  `UITableView` cells provide hardware keyboard focus/navigation on iPadOS; add
  `ViewPointerInteraction` (as in `TableViewIdentityCell`) or
  `UIButton.pointerInteractionEnabled = YES` (as in `TableViewTextButtonCell`)
  when building custom interactive subviews.
- **Disabled & badge semantics**: Set `textDisabled = YES` and
  `userInteractionEnabled = NO` (or `UIAccessibilityTraitNotEnabled` on disabled
  rows; keep `userInteractionEnabled = YES` with
  `UITableViewCellSelectionStyleNone` for purely informational non-tappable rows
  like `TableViewAccountModeNonTappable` so VoiceOver does not announce
  "dimmed"). Append localized accessibility hints for badges
  (`IDS_IOS_NEW_FEATURE_ACCESSIBILITY_HINT`,
  `IDS_IOS_ITEM_WARNING_BADGE_ACCESSIBILITY_HINT`, `IDS_IOS_OPENS_IN_NEW_TAB`).

### 3. Icon Usage Guidelines

- **Choose the right leading configuration**:
  - Use `ColorfulSymbolContentConfiguration` (`30×30pt`, `7pt` corner radius,
    `18pt` Medium white SF/custom symbol) for Settings categories and Chrome
    feature rows, choosing backgrounds from the semantic `500`-level palette
    (`kBlue500Color`, `kGreen500Color`, `kYellow500Color`, `kOrange500Color`,
    `kPink500Color`, `kPurple500Color`, `kRed500Color`, `kGrey500Color`).
  - Use `FaviconContentConfiguration` (`30×30pt` `FaviconContainerView` with
    `16×16pt` `FaviconView`) for web URLs, bookmarks, history, and reading-list
    rows so site favicons and fallback monograms render consistently.
  - Use `ImageContentConfiguration` for custom-sized images, avatars, or
    trailing status icons (`BadgeType::kWarning`, account error/managed icons).
- **Use subtle tinting for passive trailing indicators**: Rely on UIKit's
  `UITableViewCellAccessoryDisclosureIndicator` for navigation chevrons, or tint
  custom passive accessories (`SymbolChevronForward`, `SymbolExternalLink`) with
  `kTextQuaternaryColor` so they do not compete with interactive blue
  (`kBlueColor`) controls such as `InfoButtonContentView` or selected
  checkmarks.
- **Maintain leading alignment across peer rows**: When a section mixes rows
  with `30×30pt` leading icons and rows without icons, set
  `reservesLeadingSpace = YES` on the icon-less configurations so both the text
  column and `separatorInsets` align seamlessly.
