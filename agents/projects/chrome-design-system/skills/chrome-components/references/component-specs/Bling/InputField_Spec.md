# Input Field Spec (Bling)

This document maps the specifications of the **Input Field** (Bling) component
across Figma and code.

______________________________________________________________________

## Overview

The **Input Field** lets users enter or edit short, specific pieces of text,
modeled in the Bling Design Kit as two variants: a borderless list-row
`Text-field` with a trailing clear action and a filled pill-shaped `Text-input`
with an optional trailing visibility icon for secure entry. On iOS, Chrome
builds input fields on UIKit's `UITextField` and `UITextView`, wrapped in shared
table cells (`TableViewTextEditItem`, `TableViewMultiLineTextEditItem`,
`BYOTextFieldItem`) and alert configurations (`TextFieldConfiguration`) rather
than a standalone filled pill input view.

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                                                                                                                                                                              | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                            |
| :----------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Text-field`<br>`Text-input`                                                                                                                                                                                                                                                                                 | `UITextField` / `UITextView` (UIKit)<br>`TableViewTextEditItem` / `TableViewTextEditCell`<br>`TableViewMultiLineTextEditItem` / `TableViewMultiLineTextEditCell`<br>`BYOTextFieldItem` / `BYOTextFieldCell`<br>`TextFieldConfiguration`                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                |
| **Source Files**   | [Figma Link: `Text-field` (`3130:11202`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=3130-11202&m=dev)<br>[Figma Link: `Text-input` (`6147:7554`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=6147-7554&m=dev) | [ios/chrome/browser/shared/ui/table_view/cells/table_view_text_edit_item.h](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_text_edit_item.h)<br>[ios/chrome/browser/shared/ui/table_view/cells/table_view_multi_line_text_edit_item.h](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_multi_line_text_edit_item.h)<br>[ios/chrome/browser/settings/ui_bundled/cells/byo_textfield_item.h](//src/ios/chrome/browser/settings/ui_bundled/cells/byo_textfield_item.h)<br>[ios/chrome/browser/shared/ui/elements/text_field_configuration.h](//src/ios/chrome/browser/shared/ui/elements/text_field_configuration.h)<br>[ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm](//src/ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm) |

> Source page:
> [`Text-field/Text-input` (`3240:5550`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=3240-5550)
> — showcase and guidance canvas containing `Core-components/Text-field`
> (`3240:5551`), `Text-input` (`6148:7044`), and `Guidance/Text-field`
> (`3240:5565`). Both main component sets (`Text-field` `3130:11202` and
> `Text-input` `6147:7554`) live in the Admin Core container `4095:16073`.
>
> `UITextField` and `UITextView` come from Apple's UIKit framework, with
> app-wide cursor and selection tinting inherited from `UIWindow.tintColor` set
> in
> [appearance_customization.mm](//src/ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm).
> Shared form cells power Autofill, Password Manager, Infobar modals, and Pinned
> Sites, while feature-local inputs include
> [BookmarkTextFieldItem](//src/ios/chrome/browser/bookmarks/ui_bundled/cells/bookmark_text_field_item.h),
> [AlertViewController](//src/ios/chrome/browser/alert_view/ui_bundled/alert_view_controller.mm),
> [CreateTabGroupViewController](//src/ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/create_tab_group_view_controller.mm),
> [SyncEncryptionPassphraseTableViewController](//src/ios/chrome/browser/settings/ui_bundled/sync/sync_encryption_passphrase_table_view_controller.mm),
> [UnitTypeValueFieldCell](//src/ios/chrome/browser/unit_conversion/ui_bundled/unit_type_value_field_cell.h),
> and
> [NewPasswordTableCell](//src/ios/chrome/credential_provider_extension/ui/new_password_table_cell.mm).

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes:

- `Text-field` (`3130:11202`): `State` (Focused | Text entered), plus boolean
  component properties `blueCursor`, `showSeparator`, `text`, and `closeIcon`
  (on `State=Text entered`).
- `Text-input` (`6147:7554`): `State` (Focused | Text entered), plus component
  properties `rightIcon`, `password`, `showPassword`, `showHighlight`,
  `showCaretFront`, `showCaretEnd`, `instanceRhsIcon` (on `State=Focused`), and
  `hiddenPassword`, `showHiddenPassword` (on `State=Text entered`).

| Feature / Variant                          | Figma Component                                                                                                                               | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     |
| :----------------------------------------- | :-------------------------------------------------------------------------------------------------------------------------------------------- | :-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **List-Row Input — Focused (Empty)**       | `Text-field`: `State=Focused` (`blueCursor`, `showSeparator`, `text`)                                                                         | Focused `UITextField` inside `TableViewTextEditCell` (e.g., [autofill_profile_edit_table_view_helper.mm](//src/ios/chrome/browser/autofill/ui_bundled/address_editor/autofill_profile_edit_table_view_helper.mm), [pinned_site_form_view_controller.mm](//src/ios/chrome/browser/content_suggestions/most_visited_tiles/ui/pinned_site_form_view_controller.mm)), `BYOTextFieldCell`, or `BookmarkTextFieldCell` displaying placeholder text and system cursor.                                                 |
| **List-Row Input — Text Entered**          | `Text-field`: `State=Text entered` (`blueCursor`, `closeIcon`, `showSeparator`, `text`)                                                       | Editing `UITextField` with non-empty `text`, system insertion caret, and native `clearButtonMode = UITextFieldViewModeWhileEditing` (`TableViewTextEditCell`, `BookmarkTextFieldCell`).                                                                                                                                                                                                                                                                                                                         |
| **Pill / Filled Input — Focused**          | `Text-input`: `State=Focused` (`password`, `showPassword`, `showHighlight`, `showCaretFront`, `showCaretEnd`, `rightIcon`, `instanceRhsIcon`) | No shared pill-shaped filled input class. Closest equivalents: `CreateTabGroupViewController` (`UITextField` in a rounded translucent container), `AlertViewController` (`TextFieldConfiguration` inside a bordered rounded stack), and `UITextField` with `secureTextEntry = YES` in `BYOTextFieldCell` ([sync_encryption_passphrase_table_view_controller.mm](//src/ios/chrome/browser/settings/ui_bundled/sync/sync_encryption_passphrase_table_view_controller.mm)).                                        |
| **Pill / Filled Input — Masked / Entered** | `Text-input`: `State=Text entered` (`hiddenPassword`, `showHiddenPassword`, `rightIcon`)                                                      | `TableViewTextEditItem.textFieldSecureTextEntry = YES` or masked value `kMaskedPassword` (`@"••••••••"`) in [password_details_table_view_controller.mm](//src/ios/chrome/browser/settings/ui_bundled/password/password_details/password_details_table_view_controller.mm) and [infobar_password_table_view_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/modals/infobar_password_table_view_controller.mm); `UITextField.secureTextEntry = YES` in `BYOTextFieldItem` / `TextFieldConfiguration`. |
| **Trailing Clear Button**                  | `Text-field`: `closeIcon` (`xmark.circle.fill` on `State=Text entered`)                                                                       | `UITextField.clearButtonMode = UITextFieldViewModeWhileEditing` in `TableViewTextEditCell` and `BookmarkTextFieldCell`; custom `rightView` button with `SymbolXMarkCircleFill` in `CreateTabGroupViewController`.                                                                                                                                                                                                                                                                                               |
| **Trailing Visibility / Identifying Icon** | `Text-input`: `rightIcon`, `instanceRhsIcon` (default SF Symbol `eye`)                                                                        | `TableViewTextEditItem.identifyingIcon` / `identifyingIconEnabled` rendered via `TableViewTextEditCell.identifyingIconButton` (`ExtendedTouchTargetButton`) using `SymbolShowAction` (`eye`) and `SymbolHideAction` (`eye.slash`) in Password Details and Password Infobar modals; `NewPasswordTableCell.hidePasswordButton` in Credential Provider Extension.                                                                                                                                                  |
| **Top Hairline Separator**                 | `Text-field`: `showSeparator` (`Separator` instance `2223:4431`)                                                                              | Managed by `UITableView` row separators between adjacent cells (not owned by the `UITextField`); `AlertViewController` adds `kSeparatorColor` hairlines between stacked fields prior to iOS 26.                                                                                                                                                                                                                                                                                                                 |
| **Leading Field Label & Required (`*`)**   | *(Not modeled)*                                                                                                                               | `TableViewTextEditItem.fieldNameLabelText` (`UILabel` leading the `UITextField`, appending `"*"` when `required = YES`); `TableViewMultiLineTextEditItem.label`; `BookmarkTextFieldCell.titleLabel`.                                                                                                                                                                                                                                                                                                            |
| **Multi-Line Text Input**                  | *(Not modeled)*                                                                                                                               | `TableViewMultiLineTextEditItem` / `TableViewMultiLineTextEditCell` hosting a non-scrolling auto-expanding `UITextView` (used for Password Notes in [password_details_table_view_controller.mm](//src/ios/chrome/browser/settings/ui_bundled/password/password_details/password_details_table_view_controller.mm)).                                                                                                                                                                                             |
| **Validation Error State**                 | *(Not modeled)*                                                                                                                               | `TableViewTextEditItem#setHasValidText:NO` and `TableViewMultiLineTextEditItem.validText = NO` tint text `kRedColor` and display `TableViewTextEditItemIconTypeError` (`SymbolErrorCircleFill`).                                                                                                                                                                                                                                                                                                                |
| **Idle / Read-Only / Disabled State**      | *(Not modeled)*                                                                                                                               | `TableViewTextEditItem.textFieldEnabled = NO` (with optional `TableViewTextEditItemIconTypeEdit` pencil indicator when `hideIcon = NO`); `TableViewMultiLineTextEditItem.editingEnabled = NO` (`textView.editable = NO`); `BookmarkTextFieldCell` resting color `kTextSecondaryColor`.                                                                                                                                                                                                                          |
| **Alert / Dialog Text Input**              | *(Illustrated in `Guidance/Text-field`, not a standalone component)*                                                                          | `TextFieldConfiguration` rendered inside `AlertViewController` (used by HTTP Auth and JavaScript prompt overlays in [http_auth_overlay.mm](//src/ios/chrome/browser/overlays/model/public/web_content_area/http_auth_overlay.mm) and [java_script_prompt_dialog_overlay.mm](//src/ios/chrome/browser/overlays/model/public/web_content_area/java_script_prompt_dialog_overlay.mm)).                                                                                                                             |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

| Design Attribute                      | Figma Design Token                                                                                                                                                                                                                                                                                                                                                                                                                                                                        | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                             |
| :------------------------------------ | :---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **`Text-field` Container Fill**       | Transparent (inherits parent list surface)                                                                                                                                                                                                                                                                                                                                                                                                                                                | `TableViewTextEditItem` & `TableViewMultiLineTextEditItem`: `kGroupedSecondaryBackgroundColor` (`#FFFFFF` light / `#353739` dark) by default; `textFieldBackgroundColor` can override (e.g., `UIColor.clearColor` in Password Details; `UIColor.clearColor` in `BYOTextFieldItem` passphrase).                                                                                                                                                                                          |
| **`Text-input` Container Fill**       | `bling/sys/fills/secondary`<br>(`#78788029`)                                                                                                                                                                                                                                                                                                                                                                                                                                              | No shared pill-input fill. `AlertViewController` field container uses `kSecondaryBackgroundColor` (`#F1F3F4` / `#353739`); `CreateTabGroupViewController` uses `kSolidWhiteColor` at `70%` alpha. *(Semantic `kTextfieldBackgroundColor` `#E8EAED` / `#5F6367` and `kTextfieldFocusedBackgroundColor` `#DADCE0` / `#FFFFFF` at `25%` exist in [semantic_color_names.h](//src/ios/chrome/common/ui/colors/semantic_color_names.h) but are used by the omnibox/fakebox, not form cells.)* |
| **Entered Text Color**                | `Text-field` (`State=Text entered`) & `Text-input` (`State=Focused`): `bling/sys/text/primary` (`#000000`)<br>`Text-input` (`State=Text entered` masked `"•••••"`): `bling/sys/text/quaternary` (`#3C3C433D`)                                                                                                                                                                                                                                                                             | `kTextPrimaryColor` (`#000000` light / `#FFFFFF` dark) in `TableViewTextEditItem`, `TableViewMultiLineTextEditItem`, and `NewPasswordTableCell`. Read-only masked passwords in Password Details and resting `BookmarkTextFieldCell` values use `kTextSecondaryColor` (`#0D0D0F` at `66%` / `#EBEBF5` at `60%`).                                                                                                                                                                         |
| **Placeholder Text Color**            | `Text-field` (`State=Focused`): `bling/sys/text/quaternary` (`#3C3C433D`)                                                                                                                                                                                                                                                                                                                                                                                                                 | `TableViewTextEditItem` & `CreateTabGroupViewController`: `kTextSecondaryColor` (`#0D0D0F` at `66%` / `#EBEBF5` at `60%`).<br>`BYOTextFieldItem`, `AlertViewController`, `BookmarkTextFieldItem`: UIKit default `UIColor.placeholderTextColor`.<br>*(Semantic `kTextfieldPlaceholderColor` `#80868A` / `#BDC1C5` is unused by shared form cells.)*                                                                                                                                      |
| **Cursor / Insertion Caret**          | `bling/sys/background/iOS-system/blue` (`#0088FF`), `2×21px` (`Text-field`) / `2×22px` (`Text-input`), corner radius `bling/shape/corner-radius/10` (`10px`)                                                                                                                                                                                                                                                                                                                              | UIKit system insertion caret inheriting `UIWindow.tintColor` → `kBlueColor` (`blue_color.colorset`: `#1A73E8` light / `#8AB4F8` dark, set in [appearance_customization.mm](//src/ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm)).                                                                                                                                                                                                                                |
| **Text Selection Highlight**          | `Text-input` (`State=Focused`): `bling/ref/color/static/blue/600` (`#1A73E8`) at `25%` opacity (`mix-blend-multiply`, `18px` height)                                                                                                                                                                                                                                                                                                                                                      | UIKit system selection highlight derived from `tintColor` (`kBlueColor`: `#1A73E8` / `#8AB4F8` at system alpha). *(Semantic `kTextfieldHighlightBackgroundColor` `#E8F0FE` at `80%` / `5%` is omnibox-only.)*                                                                                                                                                                                                                                                                           |
| **Error Text & Icon Color**           | *(Not modeled)*                                                                                                                                                                                                                                                                                                                                                                                                                                                                           | `kRedColor` (`red_600_color.colorset`: `#D93025` light / `#F28B82` dark) applied to text and `SymbolErrorCircleFill` (`exclamationmark.circle.fill`) in `TableViewTextEditItem` and `TableViewMultiLineTextEditItem`.                                                                                                                                                                                                                                                                   |
| **Top Separator / Container Border**  | `Text-field`: `bling/sys/outline/separator-vibrant` (`#E6E6E6`), `0.5px` min-height (`1px` layer)<br>`Text-input`: none                                                                                                                                                                                                                                                                                                                                                                   | `UITableView` row separators (`kSeparatorColor`: `#E8EAEC` / `#474C50`, `1px` display hairline). `AlertViewController` outlines its stacked container with a `1px` `kSeparatorColor` border.                                                                                                                                                                                                                                                                                            |
| **Trailing Clear Button**             | `Text-field` (`State=Text entered`): SF Symbol `xmark.circle.fill`, `17px` SF Pro Regular, `bling/sys/text/quaternary` (`#3C3C433D`)                                                                                                                                                                                                                                                                                                                                                      | Native `UITextField.clearButtonMode = UITextFieldViewModeWhileEditing` (UIKit system-drawn `xmark.circle.fill`). `CreateTabGroupViewController` uses custom `SymbolXMarkCircleFill` (`20pt`, `kSolidBlackColor` at `34%` alpha, `40×40pt` button).                                                                                                                                                                                                                                      |
| **Trailing Visibility / Action Icon** | `Text-input`: SF Symbol `eye` in `24×24px` frame, `Symbols/Extra Small (Medium)` (`14px`/`22px`, SF Pro Medium `510`), `bling/sys/text/primary` (`#000000`, Focused) / `bling/sys/text/quaternary` (`#3C3C433D`, Text entered)                                                                                                                                                                                                                                                            | `TableViewTextEditCell.identifyingIconButton` (`ExtendedTouchTargetButton`, `44×44pt` min touch target): `SymbolShowAction` (`eye`) / `SymbolHideAction` (`eye.slash`) at `15pt` (`kSymbolSize`), template-tinted with `kBlueColor`. Edit indicator uses `SymbolEditAction` (`pencil`, `15pt` inside `18×18pt` `iconView`, `kGrey400Color` `#BDC1C6` / `#9AA0A6`).                                                                                                                      |
| **Typography (Input & Placeholder)**  | `Text-field` & `Text-input` (`Focused`): `Body/Large (Medium)` — `bling/font/font-family/default` (`SF Pro`), `bling/font/font-weight/medium` (`510`), `bling/font/font-size/body/body-large` (`17px`), `bling/font/line-height/body/body-large` (`22px`), `bling/font/letter-spacing/body/body-large-tight` (`-0.41px`)<br>`Text-input` (`Text entered`): `Body/Large (Regular)` — `SF Pro` Regular (`400`), `17px`/`22px`, `bling/font/letter-spacing/body/body-large-wide` (`-0.43px`) | `UIFontTextStyleBody` (`17pt` SF Pro Regular `400` at default Dynamic Type, `22pt` line height, `adjustsFontForContentSizeCategory = YES`) in `TableViewTextEditCell`, `TableViewMultiLineTextEditCell` (`textView`), `BookmarkTextFieldCell`, `AlertViewController`, and `SyncEncryptionPassphraseTableViewController`. (`TableViewMultiLineTextEditCell.textLabel` uses `UIFontTextStyleSubheadline`, `15pt`; `CreateTabGroupViewController` uses `UIFontTextStyleTitle1`, `28pt`.)   |
| **Height & Frame Size**               | `Text-field`: `270×52px` main (`51px` inner text container; clipped to `238×26px` on showcase canvas)<br>`Text-input`: `250×52px`                                                                                                                                                                                                                                                                                                                                                         | Auto-sized via Dynamic Type above `kChromeTableViewCellHeight` (`52pt` minimum in [table_view_cells_constants.mm](//src/ios/chrome/common/ui/table_view/table_view_cells_constants.mm)), driven by `14pt` top/bottom padding (`kTableViewOneLabelCellVerticalSpacing` in `TableViewTextEditCell`, `TableViewMultiLineTextEditCell`, and `BYOTextFieldCell`; `11pt` in `BookmarkTextFieldCell`; `8pt` in `AlertViewController`).                                                         |
| **Horizontal Padding**                | `bling/shape/spacing/16` (`16px`) leading and trailing on both `Text-field` and `Text-input`                                                                                                                                                                                                                                                                                                                                                                                              | `kTableViewHorizontalSpacing` (`16pt`) leading and trailing in `TableViewTextEditCell`, `TableViewMultiLineTextEditCell`, and `BYOTextFieldCell` (`kHorizontalPadding = 16pt`); `16pt` leading / `24pt` trailing in `BookmarkTextFieldCell`; `8pt` (`kTextfieldInset`) in `AlertViewController`; `16pt` in `CreateTabGroupViewController`.                                                                                                                                              |
| **Corner Radius**                     | `Text-field`: `0px` (rectangular list row)<br>`Text-input`: `bling/shape/corner-radius/26` (`26px` full pill for `52px` height)                                                                                                                                                                                                                                                                                                                                                           | `TableViewTextEditCell` / `TableViewMultiLineTextEditCell` / `BYOTextFieldCell`: `0pt` (inherits inset-grouped `UITableView` section radius); `AlertViewController`: `5pt` (`kTextFieldCornerRadius`); `CreateTabGroupViewController`: `17pt` (`kTitleBackgroundCornerRadius`). No shared `26pt` pill text field exists.                                                                                                                                                                |
| **Internal Spacing / Gaps**           | `Text-field`: `bling/shape/spacing/1` (`1px` cursor-to-text gap), `bling/shape/spacing/2` (`2px` inner vertical padding)<br>`Text-input`: space-between layout between text and `24×24px` trailing icon                                                                                                                                                                                                                                                                                   | `TableViewTextEditCell`: `kLabelAndFieldGap` (`5pt`) between label, `UITextField`, `iconView`, and `identifyingIconButton` (`kTableViewVerticalSpacing` = `8pt` vertical gap in Accessibility stacked layout); `TableViewMultiLineTextEditCell`: `14pt` vertical gap between label and `UITextView`.                                                                                                                                                                                    |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. No shared pill-shaped filled `Text-input` component in Bling

- **Figma**: Defines `Text-input` (`6147:7554`) as a `52px`-tall, `26px`-radius
  pill filled with `bling/sys/fills/secondary` (`#78788029`), and illustrates
  this pill input inside an iOS 26 alert in `Guidance/Text-field` (`3240:5565`).
- **Bling (iOS)**: There is no shared pill-shaped text input view. Form inputs
  live inside inset-grouped table cells (`TableViewTextEditCell`,
  `BYOTextFieldCell`), `AlertViewController` renders `TextFieldConfiguration`
  entries in a `5pt`-radius `kSecondaryBackgroundColor` container with a `1px`
  `kSeparatorColor` outline, and `CreateTabGroupViewController` builds a bespoke
  `17pt`-radius translucent container.

### 2. Unused `kTextfield*` semantic tokens and fragmented placeholder colors

- **Figma**: Uses `bling/sys/text/quaternary` (`#3C3C433D`) for placeholders and
  `bling/sys/fills/secondary` (`#78788029`) for filled input backgrounds.
- **Bling (iOS)**:
  [semantic_color_names.h](//src/ios/chrome/common/ui/colors/semantic_color_names.h)
  defines `kTextfieldBackgroundColor`, `kTextfieldFocusedBackgroundColor`,
  `kTextfieldHighlightBackgroundColor`, and `kTextfieldPlaceholderColor`, but
  shared form cells do not use them (they are consumed primarily by the omnibox
  and NTP fakebox). Instead, `TableViewTextEditItem` tints placeholders with
  `kTextSecondaryColor` (`#0D0D0F` at `66%` light / `#EBEBF5` at `60%` dark),
  while `BYOTextFieldItem`, `AlertViewController`, and `BookmarkTextFieldItem`
  fall back to UIKit's default `UIColor.placeholderTextColor`.

### 3. Caret and selection color mismatch (iOS System Blue vs. Chrome Blue)

- **Figma**: Uses `bling/sys/background/iOS-system/blue` (`#0088FF`) for the
  insertion cursor in both `Text-field` and `Text-input`, while mixing
  `bling/ref/color/static/blue/600` (`#1A73E8` at `25%`) for the selection
  highlight in `Text-input`.
- **Bling (iOS)**:
  [appearance_customization.mm](//src/ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm)
  overrides `UIWindow.tintColor` app-wide to `kBlueColor` (`#1A73E8` light /
  `#8AB4F8` dark), so UIKit renders both the insertion caret and selection
  highlight in Chrome Blue rather than iOS System Blue.

### 4. Typography weight divergence (`Medium` vs. `Regular`)

- **Figma**: Styles `Text-field` (both states) and `Text-input`
  (`State=Focused`) with `Body/Large (Medium)` (`SF Pro` weight `510`,
  `17px`/`22px`), while switching `Text-input` (`State=Text entered`) to
  `Body/Large (Regular)` (weight `400`).
- **Bling (iOS)**: All shared form input controls (`TableViewTextEditCell`,
  `TableViewMultiLineTextEditCell`, `BookmarkTextFieldCell`,
  `AlertViewController`, `SyncEncryptionPassphraseTableViewController`) use
  `UIFontTextStyleBody` (`SF Pro` Regular `400`, `17pt` at default Dynamic Type)
  consistently across focused, empty, and entered states.

### 5. Composite label-plus-field cells vs. bare input rows

- **Figma**: Models `Text-field` (`3130:11202`) as a bare leading-aligned value
  without a field name label.
- **Bling (iOS)**: `TableViewTextEditCell` and `BookmarkTextFieldCell` pair a
  leading `UILabel` with a trailing-aligned `UITextField` on one line at
  standard Dynamic Type sizes, then switch to a two-line leading-aligned stack
  at Accessibility content sizes; `TableViewMultiLineTextEditCell` always stacks
  a `Subheadline` label above a `UITextView`.

### 6. Password masking and reveal icon behavior divergence

- **Figma**: `Text-input` shows the trailing `eye` icon in both `State=Focused`
  and `State=Text entered` (switching from `bling/sys/text/primary` to
  `bling/sys/text/quaternary`) and does not model an `eye.slash` revealed state.
- **Bling (iOS)**: In
  [password_details_table_view_controller.mm](//src/ios/chrome/browser/settings/ui_bundled/password/password_details/password_details_table_view_controller.mm),
  passwords are exposed while editing and the `eye` icon is hidden during edit
  mode; in read-only mode (and in
  [infobar_password_table_view_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/modals/infobar_password_table_view_controller.mm)),
  the trailing `ExtendedTouchTargetButton` toggles between `SymbolShowAction`
  (`eye`) and `SymbolHideAction` (`eye.slash`) tinted `kBlueColor` at `15pt`.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. Missing idle, disabled, and validation error states in Figma

Both `Text-field` and `Text-input` model only `State=Focused` and
`State=Text entered`. Figma does not model unfocused empty/resting states,
disabled or read-only rows (`textFieldEnabled = NO`, `editingEnabled = NO`), or
invalid validation states (`hasValidText = NO` / `validText = NO` with
`kRedColor` text and `SymbolErrorCircleFill`), all of which are core states of
`TableViewTextEditItem` and `TableViewMultiLineTextEditItem`.

### 2. Multi-line text input is unmodeled in Figma

Figma only covers single-line inputs. Bling provides
`TableViewMultiLineTextEditItem` / `TableViewMultiLineTextEditCell`
(`UITextView` with `scrollEnabled = NO`) for multi-line fields such as Password
Notes.

### 3. Multiple trailing icon slots in `TableViewTextEditCell`

Figma supports only one trailing icon at a time (`xmark.circle.fill` in
`Text-field` or `eye` in `Text-input`). `TableViewTextEditCell` simultaneously
supports UIKit's native `UITextField` clear button while editing, a status
`iconView` (`SymbolEditAction` pencil or `SymbolErrorCircleFill` error), and an
interactive `identifyingIconButton` (password reveal toggle or card network
icon).

### 4. Showcase canvas clipping and top-separator ownership

The main `Text-field` component (`3130:11202`) is `52px` tall and embeds a top
hairline `Separator`, whereas the showcase card (`3240:5551`) resizes its
instances (`3240:7223`, `3240:7228`) to `238×26px` with clipping enabled, hiding
the separator. In Bling `UITableView` forms, separators belong to the table view
between rows rather than inside the text field itself.

### 5. `Text-input` semantic naming and low-contrast masked text

Although `Text-input` (`6147:7554`) is named generically and links to Apple's
`UITextInteraction.textInput` documentation, its component properties
(`password`, `hiddenPassword`, `eye`) are specialized for secure password entry,
and `State=Text entered` styles the entered masked bullets (`"•••••"`) and `eye`
icon in `bling/sys/text/quaternary` (`#3C3C433D`, ~24% opacity), which is
substantially lower contrast than Bling's entered or masked password text
(`kTextPrimaryColor` / `kTextSecondaryColor`).

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- Use a single-line text field to request a small, specific piece of information
  such as a name, email address, URL, or passphrase; use a multi-line text area
  when users need to enter longer free-form notes.
- Always show a concise placeholder hint inside the field (paired with a clear
  field label in form lists) so users immediately understand the expected input.
- Match the field's width and height to the quantity and format of anticipated
  text so users can read and review what they typed without unnecessary
  scrolling or truncation.
- Use borderless list-row text fields inside inset-grouped forms and settings
  screens, and reserve filled pill-shaped text inputs for standalone prompts,
  alerts, and password or passphrase entry.
- Provide a trailing clear button while editing non-empty text so users can
  reset the field with a single tap, and include a clear show/hide visibility
  toggle on masked password fields when verification is helpful.
- Mark required fields and validation errors explicitly using text and an error
  indicator rather than relying on color alone.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **VoiceOver & focus routing**: When a `TableViewTextEditCell`'s `textField` or
  `identifyingIconButton` is enabled, set `cell.isAccessibilityElement = NO` so
  VoiceOver focuses the interactive control directly; when read-only, keep
  `cell.isAccessibilityElement = YES` and omit secret text when
  `secureTextEntry = YES`. Append `IDS_IOS_FIELD_REQUIRED_ACCESSIBILITY_LABEL`
  to `textField.accessibilityLabel` on required fields, and always set explicit
  reveal/hide `accessibilityLabel` strings on password visibility buttons.
- **Touch targets**: Standard `TableViewTextEditCell` rows satisfy at least
  `kChromeTableViewCellHeight` (`52pt`), exceeding Apple HIG's `44×44pt`
  minimum. Trailing action buttons inside cells must use
  `ExtendedTouchTargetButton` (minimum `44×44pt` circular hit area) so compact
  `15–20pt` icons remain easy to tap.
- **Dynamic Type**: Enable `adjustsFontForContentSizeCategory = YES` with
  `UIFontTextStyleBody` on every `UITextField` and `UITextView`. In
  label-plus-field cells (`TableViewTextEditCell`, `BookmarkTextFieldCell`),
  observe `UITraitPreferredContentSizeCategory` and switch from a horizontal
  single-line layout to a stacked vertical layout when
  `UIContentSizeCategoryIsAccessibilityCategory` is `YES`.
- **Keyboard configuration & hardware keyboards**: Configure appropriate
  `keyboardType` (e.g., `UIKeyboardTypeURL`, `UIKeyboardTypeDecimalPad`),
  `autocapitalizationType`, `autocorrectionType`, and `returnKeyType`
  (`UIReturnKeyNext` to advance through forms, `UIReturnKeyDone` to submit).
  Support Escape dismissal (`UIKeyCommand.cr_close`) in modal form sheets and
  rely on native UIKit Tab/Return traversal on iPadOS hardware keyboards.
- **Right-to-Left (RTL)**: Use `leadingAnchor`/`trailingAnchor` Auto Layout
  constraints and `UseRTLLayout()` for label/field text alignment so horizontal
  and stacked input rows mirror cleanly in RTL locales.

### 3. Icon Usage Guidelines

- **Clear button**: Prefer UIKit's native
  `UITextField.clearButtonMode = UITextFieldViewModeWhileEditing` for standard
  single-line fields. Only build a custom `rightView` clear button (using SF
  Symbol `xmark.circle.fill` / `SymbolXMarkCircleFill`) when the container's
  custom styling requires custom tinting or hit-target sizing (as in
  `CreateTabGroupViewController`).
- **Password visibility toggle**: Use SF Symbols `eye` (`SymbolShowAction`) when
  the password is hidden and `eye.slash` (`SymbolHideAction`) when revealed,
  rendered inside `TableViewTextEditCell.identifyingIconButton`
  (`ExtendedTouchTargetButton`) with localized show/hide accessibility labels.
- **Edit and validation indicators**: Use `TableViewTextEditItemIconTypeEdit`
  (`SymbolEditAction` / `pencil` in `kGrey400Color`) for editable field hints
  and `TableViewTextEditItemIconTypeError` (`SymbolErrorCircleFill` /
  `exclamationmark.circle.fill` in `kRedColor`) for validation errors. Hide
  decorative edit icons while the user is actively typing so they do not crowd
  UIKit's clear button.
