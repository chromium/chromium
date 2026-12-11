# Dialog Spec (Bling)

This document maps the specifications of the **Dialog** (Bling) component across
Figma and code.

______________________________________________________________________

## Overview

The **Dialog** (also referred to as the **Message modal** or infobar modal) is a
centered, scrim-backed modal card used to inspect, edit, and confirm structured
user data—such as saved passwords, payment cards, autofill addresses,
translation options, or site permissions—typically triggered from a contextual
Message banner. On iOS (Bling), Chrome does not implement this pattern with a
single monolithic dialog class; instead, it pairs a shared modal presentation
shell (`InfobarModalOverlayCoordinator` and `InfobarModalPresentationController`
wrapping a `UINavigationController`) with feature-specific content controllers
(`InfobarPasswordContainerViewController`,
`InfobarSaveCardContainerViewController`,
`InfobarSaveAddressProfileViewController`,
`InfobarTranslateTableViewController`, and
`InfobarPermissionsTableViewController`).

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                                                                                                                                                                                                                                                                                                                                                        | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                            |
| :----------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Dialog`<br>`.base.Dialog-header`<br>`.base.Dialog-row`                                                                                                                                                                                                                                                                                                                                                                                                                                | `InfobarModalPresentationController`<br>`InfobarModalOverlayCoordinator`<br>`InfobarPasswordContainerViewController`<br>`InfobarPasswordTableViewController`<br>`InfobarSaveCardContainerViewController`<br>`InfobarSaveCardTableViewController`<br>`InfobarSaveAddressProfileViewController`<br>`InfobarTranslateTableViewController`<br>`InfobarPermissionsTableViewController`                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                      |
| **Source Files**   | [Figma Link: `Dialog` (`6027:12230`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=6027-12230&m=dev)<br>[Figma Link: `.base.Dialog-header` (`26982:30401`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=26982-30401&m=dev)<br>[Figma Link: `.base.Dialog-row` (`28066:13616`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=28066-13616&m=dev) | [ios/chrome/browser/infobars/ui_bundled/presentation/infobar_modal_presentation_controller.h](//src/ios/chrome/browser/infobars/ui_bundled/presentation/infobar_modal_presentation_controller.h)<br>[ios/chrome/browser/overlays/ui_bundled/infobar_modal/infobar_modal_overlay_coordinator.h](//src/ios/chrome/browser/overlays/ui_bundled/infobar_modal/infobar_modal_overlay_coordinator.h)<br>[ios/chrome/browser/infobars/ui_bundled/modals/infobar_password_container_view_controller.h](//src/ios/chrome/browser/infobars/ui_bundled/modals/infobar_password_container_view_controller.h)<br>[ios/chrome/browser/infobars/ui_bundled/modals/infobar_password_table_view_controller.h](//src/ios/chrome/browser/infobars/ui_bundled/modals/infobar_password_table_view_controller.h)<br>[ios/chrome/browser/infobars/ui_bundled/modals/infobar_save_card_container_view_controller.h](//src/ios/chrome/browser/infobars/ui_bundled/modals/infobar_save_card_container_view_controller.h)<br>[ios/chrome/browser/infobars/ui_bundled/modals/infobar_save_card_table_view_controller.h](//src/ios/chrome/browser/infobars/ui_bundled/modals/infobar_save_card_table_view_controller.h)<br>[ios/chrome/browser/infobars/ui_bundled/modals/autofill_address_profile/infobar_save_address_profile_view_controller.h](//src/ios/chrome/browser/infobars/ui_bundled/modals/autofill_address_profile/infobar_save_address_profile_view_controller.h)<br>[ios/chrome/browser/infobars/ui_bundled/modals/infobar_translate_table_view_controller.h](//src/ios/chrome/browser/infobars/ui_bundled/modals/infobar_translate_table_view_controller.h)<br>[ios/chrome/browser/infobars/ui_bundled/modals/permissions/infobar_permissions_table_view_controller.h](//src/ios/chrome/browser/infobars/ui_bundled/modals/permissions/infobar_permissions_table_view_controller.h) |

> Source page:
> [`Dialog` (`6460:9249`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=6460-9249)
> — documentation canvas containing showcase frame `Core-components/Dialog`
> (`6460:9309`, marked `PRODUCTION STATUS: FULLY LAUNCHED`, with instance
> `6460:9312`) and work-in-progress guidance frame `🚧 Guidance/Dialog`
> (`6460:9250`). The main `Dialog` (`6027:12230`), `.base.Dialog-header`
> (`26982:30401`), and `.base.Dialog-row` (`28066:13616`) components live in
> Admin Core container
> [`Dialog` (`6460:8860`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=6460-8860&m=dev).
>
> Supporting Bling files:
> [infobar_modal_presentation_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/presentation/infobar_modal_presentation_controller.mm),
> [infobar_modal_transition_driver.h](//src/ios/chrome/browser/infobars/ui_bundled/presentation/infobar_modal_transition_driver.h)
> /
> [infobar_modal_transition_driver.mm](//src/ios/chrome/browser/infobars/ui_bundled/presentation/infobar_modal_transition_driver.mm),
> [infobar_modal_positioner.h](//src/ios/chrome/browser/infobars/ui_bundled/presentation/infobar_modal_positioner.h),
> [infobar_modal_presentation_handler.h](//src/ios/chrome/browser/infobars/ui_bundled/presentation/infobar_modal_presentation_handler.h),
> [infobar_expand_banner_animator.mm](//src/ios/chrome/browser/infobars/ui_bundled/presentation/infobar_expand_banner_animator.mm),
> [overlay_presentation_util.h](//src/ios/chrome/browser/overlays/ui_bundled/overlay_presentation_util.h)
> /
> [overlay_presentation_util.mm](//src/ios/chrome/browser/overlays/ui_bundled/overlay_presentation_util.mm),
> [infobar_modal_overlay_coordinator.mm](//src/ios/chrome/browser/overlays/ui_bundled/infobar_modal/infobar_modal_overlay_coordinator.mm),
> [infobar_modal_constants.h](//src/ios/chrome/browser/infobars/ui_bundled/modals/infobar_modal_constants.h),
> [infobar_password_container_view_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/modals/infobar_password_container_view_controller.mm),
> [infobar_password_table_view_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/modals/infobar_password_table_view_controller.mm),
> [infobar_save_card_container_view_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/modals/infobar_save_card_container_view_controller.mm),
> [infobar_save_card_table_view_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/modals/infobar_save_card_table_view_controller.mm),
> [infobar_save_address_profile_view_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/modals/autofill_address_profile/infobar_save_address_profile_view_controller.mm),
> [infobar_translate_table_view_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/modals/infobar_translate_table_view_controller.mm),
> [infobar_translate_language_selection_table_view_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/modals/infobar_translate_language_selection_table_view_controller.mm),
> [infobar_permissions_table_view_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/modals/permissions/infobar_permissions_table_view_controller.mm),
> [chrome_button.mm](//src/ios/chrome/common/ui/util/chrome_button.mm),
> [button_util.mm](//src/ios/chrome/common/ui/util/button_util.mm),
> [table_view_text_edit_item.mm](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_text_edit_item.mm),
> [table_view_detail_text_item.mm](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_detail_text_item.mm),
> [table_view_text_link_item.mm](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_text_link_item.mm),
> [table_view_text_button_item.mm](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_text_button_item.mm),
> [table_view_cell_content_view.mm](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/table_view_cell_content_view.mm),
> [table_view_cells_constants.mm](//src/ios/chrome/common/ui/table_view/table_view_cells_constants.mm),
> [symbol_configurations.mm](//src/ios/chrome/browser/shared/ui/symbols/symbol_configurations.mm),
> and
> [semantic_color_names.h](//src/ios/chrome/common/ui/colors/semantic_color_names.h).
> Note: system-style confirmation/prompt alerts (`Alert` in Figma) are
> implemented separately by
> [alert_view_controller.h](//src/ios/chrome/browser/alert_view/ui_bundled/alert_view_controller.h)
> (`AlertViewController`) and are outside the scope of this Dialog spec.

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes:

- **`Dialog`** (`6027:12230`, standalone `COMPONENT`, not a `COMPONENT_SET`): no
  variant axes; configured through boolean component properties `subheader`
  (default `false`), `row1` (default `true`), `row2` (default `true`), `row3`
  (default `true`), `row4` (default `false`), `row5` (default `false`), `row6`
  (default `false`), and `gPay` (default `false`). Composes nested instances of
  `.base.Dialog-header` (`26688:41613`), optional `List-item` subheader
  (`28103:42277`), up to six `.base.Dialog-row` slots, a `Footnote` text block
  (`6027:11466`), an optional `Logo Gpay` row (`27296:12133`), and a
  `Buttons-stack` (`6027:12737`, default showing `Primary` + `Secondary`;
  overridden to single `Primary` in showcase instance `6460:9312`).
- **`.base.Dialog-header`** (`26982:30401`, `COMPONENT_SET`): `Variant`
  (`Default` | `LHS Title`), with boolean component properties on `Default`:
  `lhsFab` (default `true`), `lhsButton` (default `false`), `rhsButton` (default
  `false`), `rhsFab` (default `true`), `title` (default `false`), and
  `separator` (default `false`).
- **`.base.Dialog-row`** (`28066:13616`, standalone `COMPONENT`, not a
  `COMPONENT_SET`): no variant axes; exposes boolean property `rowTitle`
  (default `false`) to show a semibold section heading (`Label`) above the
  embedded `List-item` (`28066:13539`).

| Feature / Variant                        | Figma Component                                                                                                                                      | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       |
| :--------------------------------------- | :--------------------------------------------------------------------------------------------------------------------------------------------------- | :---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Header: Default Bar Controls**         | `.base.Dialog-header` (`Variant=Default`; `lhsFab`, `lhsButton`, `rhsButton`, `rhsFab`, `title`, `separator`)                                        | Native `UINavigationBar` owned by `InfobarModalOverlayCoordinator`'s `UINavigationController` (`prefersLargeTitles = NO`). Each modal populates `navigationItem.leftBarButtonItem`, `rightBarButtonItem`, and `title`: Password (`Cancel` + `SymbolSettingsFilled`, no title), Save Card (`"Close"` text + centered title), Save Address (`Cancel` + `Edit` + centered title; omits `Cancel` during migration), Translate (`Cancel` only, no title), Permissions (centered title + right `Done` only).                                                            |
| **Header: Left-Aligned Title**           | `.base.Dialog-header` (`Variant=LHS Title`, `26982:30402`)                                                                                           | *(Not implemented)* — All Bling infobar modals use standard centered `UINavigationBar` titles (when present) and never render a left-aligned header title bar without buttons.                                                                                                                                                                                                                                                                                                                                                                                    |
| **Subheader / Intro Description**        | `Dialog` (`subheader=true`, `List-item` `28103:42277` in `Footnote` secondary text)                                                                  | Implemented selectively per modal: `InfobarSaveAddressProfileViewController` adds `updateModalDescriptionView` (Update mode) or `migrationPromptFooter` (Migration mode) at the top of `_contentStack` (`TableViewCellContentConfiguration.subtitle`); `InfobarPermissionsTableViewController` adds `SettingsImageDetailTextItem` (`UIFontTextStyleFootnote`, bolded host) as row 0. Password, Save Card, and Translate omit a top subheader.                                                                                                                     |
| **Key-Value & Editable Data Rows**       | `Dialog` (`row1`–`row6`, `.base.Dialog-row` wrapping `List-item`: read-only `Site`, editable `Username` with `pencil`, masked `Password` with `eye`) | `TableViewTextEditItem` / `TableViewTextEditCell` in `InfobarPasswordTableViewController` (Site, editable Username, masked Password with `eye`/`eye.slash` toggle), `InfobarSaveCardTableViewController` (Card Number + issuer icon, editable Cardholder Name, Exp Month, Exp Year, CVC with live validation), and `InfobarTranslateTableViewController` (tappable read-only Source/Target language rows that push `InfobarTranslateLanguageSelectionTableViewController`).                                                                                       |
| **Row Section Titles**                   | `.base.Dialog-row` (`rowTitle=true`, `Body/Large (Semibold)` `Label` above row)                                                                      | Implemented in `InfobarSaveAddressProfileViewController` (Update mode with old values) via `titleWithText:` (`TableViewCellContentConfiguration` with `UIFontTextStyleHeadline`) for *"New"* and *"Old"* address sections; not used in table-based Password, Save Card, Translate, or Permissions modals.                                                                                                                                                                                                                                                         |
| **Icon-Leading & Switch Data Rows**      | *(Not modeled in `Dialog` or `.base.Dialog-row`)*                                                                                                    | `InfobarSaveAddressProfileViewController` renders `TableViewCellContentConfiguration` rows with leading `ColorfulSymbolContentConfiguration` (`SymbolLocation`, `SymbolPersonFill`, `SymbolMailFill`, `SymbolPhoneFill`). `InfobarPermissionsTableViewController` renders `TableViewSwitchItem` rows (`UISwitch`) for Camera and Microphone.                                                                                                                                                                                                                      |
| **Footnote & Legal Links**               | `Dialog` (`Footnote` `6027:11466`, plain `Footnote/Footnote (Regular)` text, always visible)                                                         | Optional per modal: Password uses `TableViewDetailTextItem` (`allowMultilineDetailText = YES`, `UIFontTextStyleFootnote`); Save Card uses `TableViewTextLinkItem` (`UITextView` with tappable blue links in `kBlueColor` that dismiss the modal and open URLs); Save Address uses `TableViewCellContentConfiguration.subtitle` when saving/migrating to an account; Translate and Permissions have no bottom footnote.                                                                                                                                            |
| **Payments Brand Logo**                  | `Dialog` (`gPay=true`, `Logo Gpay` `44×19px`)                                                                                                        | `InfobarSaveCardTableViewController` attaches a `26pt`-tall multicolor **Google Wallet** logo (`SymbolGoogleWallet` / `SymbolGoogleWalletV2` under `GOOGLE_CHROME_BRANDING`, or `logoIcon` fallback) inside the last `TableViewTextLinkCell`, replacing the legacy Google Pay mark shown in Figma.                                                                                                                                                                                                                                                                |
| **Action Buttons Stack**                 | `Dialog` (`Actions` → `Buttons-stack`: `Primary` + `Secondary` in main; single `Primary` in showcase)                                                | Modernized modals (`InfobarPasswordContainerViewController`, `InfobarSaveCardContainerViewController`, `InfobarSaveAddressProfileViewController`) use `ChromeButton` (`ChromeButtonStylePrimary`, optional `ChromeButtonStyleSecondary`). `InfobarTranslateTableViewController` still uses legacy `TableViewTextButtonItem` rows (up to 5 buttons). `InfobarPermissionsTableViewController` has no bottom action buttons.                                                                                                                                         |
| **Inline Validation & Upload Progress**  | *(Not modeled — resting state only)*                                                                                                                 | `InfobarSaveCardTableViewController` validates cardholder name, expiration month/year, and CVC live (highlighting invalid values in `kRedColor` with `SymbolErrorCircleFill` and disabling `_saveButton`), and transitions `_saveButton` to loading spinner (`PrimaryButtonImageSpinner`) and completion checkmark (`PrimaryButtonImageCheckmark`, `tunedDownStyle = YES`) while locking fields. `InfobarPasswordTableViewController` disables Save when credentials are already saved or password is empty and updates the button label when username is edited. |
| **Presentation & Multi-Page Navigation** | *(Not modeled — single static card on scrim)*                                                                                                        | `InfobarModalPresentationController` fades in `kScrimBackgroundColor` alongside presentation (`UIModalPresentationCustom`, `shouldPresentInFullscreen = NO`), taps on the scrim dismiss the keyboard (`endEditing:`) without dismissing the modal, and `InfobarModalOverlayCoordinator`'s `UINavigationController` supports pushing secondary screens inside the same modal card (e.g., `InfobarTranslateLanguageSelectionTableViewController`) and dynamic resizing via `resizeInfobarModal`.                                                                    |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

| Design Attribute                           | Figma Design Token (`Dialog` `6027:12230`, `.base.Dialog-header` `26982:30401`, `.base.Dialog-row` `28066:13616`)                                                                                                                                                                                                                                                                                                                                            | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                        |
| :----------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Backdrop Scrim**                         | `bling/sys/overlays/scrim`<br>(`#00000033` — black at `20%` opacity)                                                                                                                                                                                                                                                                                                                                                                                         | `kScrimBackgroundColor` ([scrim_background_color.colorset](//src/ios/chrome/common/ui/colors/resources/Assets.xcassets/scrim_background_color.colorset/Contents.json): `#000000` at `40%` opacity, Display P3 — universal appearance), animated onto `containerView.backgroundColor` in `InfobarModalPresentationController`.                                                                                                                                                                                                                                                                                                                      |
| **Dialog Container Background**            | `bling/sys/background/grouped/secondary`<br>(`#FFFFFF`)                                                                                                                                                                                                                                                                                                                                                                                                      | `kBackgroundColor` ([background_color.colorset](//src/ios/chrome/common/ui/colors/resources/Assets.xcassets/background_color.colorset/Contents.json): `#FFFFFF` light / `#353739` dark, Display P3 — identical values to `kGroupedSecondaryBackgroundColor`). `TableViewTextEditItem` defaults label/field backgrounds to `kGroupedSecondaryBackgroundColor`.                                                                                                                                                                                                                                                                                      |
| **Dialog Container Corner Radius**         | `bling/shape/corner-radius/12`<br>(`12px`)                                                                                                                                                                                                                                                                                                                                                                                                                   | `kContainerCornerRadius = 13.0pt` (`InfobarModalPresentationController`, `masksToBounds = YES`, `clipsToBounds = YES`).                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                            |
| **Dialog Outer Margin & Width**            | Horizontal inset: `bling/shape/spacing/10` (`10px`)<br>Card width: `min-w: 320px`, `max-w: 420px` (sample `355px` in `375px` frame)                                                                                                                                                                                                                                                                                                                          | `ContainedModalFrameThatFit` ([overlay_presentation_util.mm](//src/ios/chrome/browser/overlays/ui_bundled/overlay_presentation_util.mm)): `kPresentedViewMargin = 10pt` on all sides inside `safeAreaLayoutGuide`, `frameWidth = fmin(safeAreaWidth - 20pt, 394pt)` (`kPresentedViewMaxWidth = 394pt`), **no minimum width floor**. Height clamped to `safeAreaHeight - 20pt`.                                                                                                                                                                                                                                                                     |
| **Dialog Container Bottom Padding**        | `bling/shape/spacing/12` (`12px`) below `Actions`                                                                                                                                                                                                                                                                                                                                                                                                            | `kButtonStackVerticalMargin = 9pt` below `_buttonStack` in `InfobarPasswordContainerViewController` and `InfobarSaveCardContainerViewController`; `kButtonVerticalInset = 9pt` on `buttonContainerWithButton:` in `InfobarSaveAddressProfileViewController`; `kStackViewVerticalSpacing = 9pt` on bottom `TableViewTextButtonCell` in Translate.                                                                                                                                                                                                                                                                                                   |
| **Header Bar Dimensions & Padding**        | `Default`: `62px` height (`9px` V `bling/shape/spacing/9`, `16px` H `bling/shape/spacing/16`)<br>`LHS Title`: `56px` height (`9px` V, `12px` H; inner `Title` `38px` height, `12px` H)                                                                                                                                                                                                                                                                       | Native `UINavigationBar` (`prefersLargeTitles = NO`, standard `44pt` height pre-iOS 26; iOS 26 adds Liquid Glass chrome and `InfobarModalOverlayCoordinator` adds `kIOS26NavigationBarPadding = 10pt` to `modalHeightForWidth:`). Pre-iOS 26 applies opaque `UINavigationBarAppearance`; iOS 26+ leaves appearance uncustomized for Liquid Glass.                                                                                                                                                                                                                                                                                                  |
| **Header Action Buttons (FAB / Text)**     | FAB: `44×44px`, radius `999px` (`bling/shape/corner-radius/fully-rounded`), `Liquid-glass-s` (`clear-s` + `shadow-s`), `Elevation +13` (`offset (0, 4)`, blur `12px`, `#1F1F1F1F`); glyph `xmark` / `gearshape.fill` at `Symbols/Small (Medium)` (`19px` / `22px`, `510`) in `24×24px` box, `bling/sys/vibrant-controls/quaternary` (`#1C1C1E`).<br>Text button: `16px` H / `13px` V padding, radius `34px`, `Body/Large (Medium)` (`17px` / `22px`, `510`). | Native `UIBarButtonItem` (`UIBarButtonSystemItemCancel`, `Edit`, `Done`, or `initWithTitle:` `"Close"`, and `SymbolSettingsFilled` `gearshape.fill` at `kInfobarSymbolPointSize = 18pt`). On iOS 26+, UIKit renders system Liquid Glass bar items automatically; on pre-iOS 26, items render as flat text/tinted glyphs inheriting `kBlueColor` (`#1A73E8` / `#8AB4F8`).                                                                                                                                                                                                                                                                           |
| **Header Title Typography & Color**        | `Headline/Headline (Semibold)`: `SF Pro` Semibold (`590`), `17px` / `22px`, `-0.4px` tracking; `bling/sys/vibrant/primary` (`#333333`)                                                                                                                                                                                                                                                                                                                       | Native `UINavigationBar` standard title (`UIFontTextStyleHeadline`, `17pt` Semibold at default Dynamic Type, system primary label color; no custom title font/color overrides in infobar modals).                                                                                                                                                                                                                                                                                                                                                                                                                                                  |
| **Row Height & Padding**                   | `List-item` min height `52px`, `16px` H padding (`bling/shape/spacing/16`), `15px` V padding (`bling/shape/spacing/15`), `8px` gap (`bling/shape/spacing/8`) between label and trailing block                                                                                                                                                                                                                                                                | `TableViewTextEditCell`: `kTableViewHorizontalSpacing = 16pt` H, `kTableViewOneLabelCellVerticalSpacing = 14pt` V (`~50pt` single-line height), `kLabelAndFieldGap = 5pt` gap between label, text field, and icons.<br>`TableViewCellContentView` (Save Address / Password footnote): min height `kChromeTableViewCellHeight = 52pt`, `16pt` H, `11pt` V (`kTableViewTwoLabelsCellVerticalSpacing`), `8pt` label gap.                                                                                                                                                                                                                              |
| **Row Section Title (`.base.Dialog-row`)** | `Body/Large (Semibold)`: `SF Pro` Semibold (`590`), `17px` / `22px`, `-0.41px` tracking; `bling/sys/action/primary-high-inverse` (`#000000`); `16px` padding all sides                                                                                                                                                                                                                                                                                       | `InfobarSaveAddressProfileViewController.titleWithText:`: `TableViewCellContentConfiguration` with `attributedTitle` using `UIFontTextStyleHeadline` (`17pt` Semibold / `22pt`), `kTextPrimaryColor` (`#000000` light / `#FFFFFF` dark), `16pt` H / `11pt` V min padding (`min-h 52pt`).                                                                                                                                                                                                                                                                                                                                                           |
| **Row Label & Value Typography**           | Label & value: `Body/Large (Regular)` (`17px` / `22px`, `-0.43px`), `bling/sys/text/primary` (`#000000`; default `.base.Dialog-row` detail uses `bling/sys/text/secondary` `#0D0D0FA8`).<br>Masked password: `Subhead/Subhead (Semibold)` (`15px` / `20px`, `-0.33px`, 7 dots `•••••••`), `bling/sys/text/primary` (`#000000`).                                                                                                                              | `TableViewTextEditCell`: both `_textLabel` and `_textField` use `UIFontTextStyleBody` (`17pt` Regular / `22pt`, Dynamic Type enabled), `kTextPrimaryColor` (`#000000` / `#FFFFFF`; `kRedColor` `#D93025` / `#F28B82` on validation error). Masked password uses `kMaskedPassword` (`••••••••`, 8 dots) in standard `UIFontTextStyleBody` (`17pt` Regular), not Semibold Subhead.                                                                                                                                                                                                                                                                   |
| **Row Trailing Icons (Edit / Eye)**        | `pencil`: `Symbols/Extra Small (Semibold)` (`14px` / `22px`, `590`) in `24×24px` frame, `bling/sys/text/secondary` (`#0D0D0FA8`), `8px` gap.<br>`eye`: `Symbols/Extra Small (Medium)` (`14px` / `22px`, `510`) in `24×24px` frame, `bling/sys/background/color/blue/600` (`#1A73E8`), `4px` gap.                                                                                                                                                             | `SymbolEditAction` (`pencil`): `kSymbolSize = 15pt` in `18×18pt` (`kEditIconLength`) `UIImageView`, `kGrey400Color` (`#BDC1C6` light / `#9AA0A6` dark), `5pt` gap.<br>`SymbolShowAction` (`eye`) / `SymbolHideAction` (`eye.slash`): `kSymbolSize = 15pt` inside `ExtendedTouchTargetButton` (`44pt` min hit area), inherits `kBlueColor` (`#1A73E8` / `#8AB4F8`), `5pt` gap. Error icon: `SymbolErrorCircleFill` (`15pt` in `20×20pt`, `kRedColor`).                                                                                                                                                                                              |
| **Row Separator**                          | `Separator` (`2223:4431`), `0.5px` wrapper (`1px` stroke), leading inset `bling/shape/spacing/12` (`12px`), `bling/sys/outline/separator-vibrant` (`#E6E6E6`)                                                                                                                                                                                                                                                                                                | Table-based modals (`Password`, `Save Card`, `Translate`): `UITableView` system hairline (`0.33pt` @3x / `0.5pt` @2x) with `separatorInset = UIEdgeInsetsMake(0, 16pt, 0, 0)` (`kTableViewHorizontalSpacing`).<br>`Save Address`: manual `0.7pt` `UIView`, `kSeparatorColor` (`#E8EAEC` light / `#474C50` dark), `kSeparatorInset = 60pt` leading.<br>`Permissions`: `UITableViewCellSeparatorStyleNone`.                                                                                                                                                                                                                                          |
| **Footnote & Subheader Text**              | `Footnote/Footnote (Regular)`: `SF Pro` Regular (`400`), `13px` / `18px`, `-0.08px` tracking; `bling/sys/text/secondary` (`#0D0D0FA8`); Footnote padding `8px` top, `12px` bottom, `16px` H                                                                                                                                                                                                                                                                  | `UIFontTextStyleFootnote` (`13pt` Regular / `18pt`), `kTextSecondaryColor` (`#0D0D0F` at `66%` light / `#EBEBF5` at `60%` dark). Password (`TableViewDetailTextItem` / `TableViewCellContentView`): `16pt` H, `11pt` V min padding (`min-h 52pt`). Save Card (`TableViewTextLinkCell`): `16pt` H, `0pt` V stack inset, links in `kBlueColor`.                                                                                                                                                                                                                                                                                                      |
| **Payments Logo**                          | `Logo Gpay` (`44×19px`) inside `14px` H / `6px` V padding                                                                                                                                                                                                                                                                                                                                                                                                    | `SymbolGoogleWallet` / `SymbolGoogleWalletV2` multicolor symbol at `kGoogleWalletLogoHeight = 26pt` inside `TableViewTextLinkCell`'s vertical stack (`16pt` H inset).                                                                                                                                                                                                                                                                                                                                                                                                                                                                              |
| **Actions Stack Margins & Spacing**        | Horizontal padding: `bling/shape/spacing/14` (`14px`)<br>Inter-button gap: `bling/shape/spacing/10` (`10px`)                                                                                                                                                                                                                                                                                                                                                 | Password & Save Card containers: `kButtonStackHorizontalMargin = 16pt`, `kButtonStackVerticalMargin = 9pt` top/bottom, `kButtonStackSpacing = 8pt` between buttons.<br>Save Address: `16pt` H, `9pt` top & bottom per button (`18pt` visual gap between Primary and Secondary).<br>Translate (legacy): `16pt` H, `9pt` V cell padding (`18pt` between buttons).                                                                                                                                                                                                                                                                                    |
| **Primary Action Button**                  | Height `50px`, radius `bling/shape/corner-radius/34` (`34px`, inner glass `999px`), padding `14px` V / `20px` H; `Liquid-glass-s` `primary-blue` (`#0077FF` fill + blur/blend layers), `Elevation +20` (`offset (0, 0)`, blur `31px`, `#0000001F`); text `Body/Large (Semibold)` (`17px` / `22px`, `-0.41px`), `bling/sys/action/primary` (`#FFFFFF`).                                                                                                       | `ChromeButton` (`ChromeButtonStylePrimary`, `ChromeButtonSizeRegular`): vertical insets `kButtonVerticalInsets = 14.5pt`, horizontal `0pt` (`~51pt` height); capsule radius on iOS 26+ (`UIButtonConfigurationCornerStyleCapsule`) / `15pt` (`kPrimaryButtonCornerRadius`) pre-iOS 26; fill `kBlueColor` (`#1A73E8` light / `#8AB4F8` dark; `kGrey400Color` at `50%` alpha disabled; `kBlue100Color` tuned-down); `UIFontTextStyleHeadline` (`17pt` Semibold), `kSolidButtonTextColor` (`#FFFFFF` light / `#202124` dark). *(Translate legacy `TableViewTextButtonItem`: `8pt` radius, `8pt` V / `40pt` H insets, `UIFontTextStyleBody` Regular.)* |
| **Secondary Action Button**                | Height `50px`, radius `34px` (inner `999px`), padding `14px` V / `20px` H; `Liquid-glass-s` (`clear-s` + `shadow-s`), `Elevation +20`; text `Body/Large (Semibold)` (`17px` / `22px`, `-0.41px`), `bling/sys/text/primary` (`#000000`).                                                                                                                                                                                                                      | `ChromeButton` (`ChromeButtonStyleSecondary`): vertical insets `14.5pt`, capsule on iOS 26+ (`glassButtonConfiguration`, clear background, `UIFontTextStyleHeadline` `17pt` Semibold, `kSolidBlackColor` `#000000` light / `#FFFFFF` dark); pre-iOS 26: transparent plain button, `UIFontTextStyleBody` `17pt` Regular, `kBlueColor` (`#1A73E8` / `#8AB4F8`). *(Translate legacy secondary rows: transparent `UIFontTextStyleBody`, `kBlueColor`, `tertiaryLabelColor` when disabled.)*                                                                                                                                                            |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. Fragmented multi-controller implementation with inconsistent migration to `ChromeButton`

- **Figma**: Models a single unified `Dialog` component (`6027:12230`) built
  from `.base.Dialog-header`, `.base.Dialog-row`, `Footnote`, and
  `Buttons-stack`.
- **Bling (iOS)**: There is no single `Dialog` view controller. Only the outer
  chrome is shared (`InfobarModalOverlayCoordinator` +
  `InfobarModalPresentationController` + `ContainedModalFrameThatFit`), while
  content layout diverges across three patterns:
  1. **Container + Table + `ChromeButton` stack (2025 pattern)**:
     [infobar_password_container_view_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/modals/infobar_password_container_view_controller.mm)
     and
     [infobar_save_card_container_view_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/modals/infobar_save_card_container_view_controller.mm)
     wrap a non-scrolling `LegacyChromeTableViewController` and a pinned
     `UIStackView` of `ChromeButton`s (`8pt` spacing, `16pt` horizontal margins)
     inside a `UIScrollView`.
  2. **Pure `UIStackView` + `TableViewCellContentConfiguration` +
     `ChromeButton`**:
     [infobar_save_address_profile_view_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/modals/autofill_address_profile/infobar_save_address_profile_view_controller.mm)
     avoids `UITableView` altogether, manually inserts `0.7pt` separator views
     inset by `60pt`, and wraps each `ChromeButton` in its own `9pt`-padded
     container (yielding an `18pt` gap between Primary and Secondary buttons
     instead of `8pt`).
  3. **Legacy `LegacyChromeTableViewController` directly as root**:
     [infobar_translate_table_view_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/modals/infobar_translate_table_view_controller.mm)
     still uses legacy `TableViewTextButtonItem` cells (`8pt` corner radius,
     `UIFontTextStyleBody` Regular, `kDisabledTintColor` `#A0A0A0` when
     disabled, `18pt` vertical gap between stacked buttons), and
     [infobar_permissions_table_view_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/modals/permissions/infobar_permissions_table_view_controller.mm)
     renders a switch list with no action buttons and no separators.

### 2. Primary action blue, scrim opacity, and container geometry drift

- **Primary button color**: Figma's Liquid Glass primary button fills with iOS
  System Blue (`#0077FF` via
  `bling/sys/materials/liquid-glass/light/primary-blue`), whereas `ChromeButton`
  (`ChromeButtonStylePrimary`) uses Chrome Blue (`kBlueColor`: `#1A73E8` light /
  `#8AB4F8` dark). Furthermore, on iOS 26.1+, `ChromeButton` works around a
  system text-contrast regression (`b/458680641`) by using
  `glassButtonConfiguration` with an explicit `backgroundColor` rather than
  `prominentGlassButtonConfiguration` with `tintColor`.
- **Scrim opacity**: Figma specifies `bling/sys/overlays/scrim` at `20%` black
  (`#00000033`), whereas `InfobarModalPresentationController` uses
  `kScrimBackgroundColor` at `40%` black (`#00000066`)—twice as dark.
- **Container corner radius & width bounds**: Figma uses `12px` corner radius
  and `320px`–`420px` width bounds; Bling uses `kContainerCornerRadius = 13pt`
  and `kPresentedViewMaxWidth = 394pt` with no minimum width floor.

### 3. Header chrome divergence across modals and iOS versions

- **Figma**: `.base.Dialog-header` (`26982:30401`) renders Liquid Glass circular
  `44×44px` FABs (`xmark` + `gearshape.fill`) by default and offers a
  `Variant=LHS Title` layout.
- **Bling (iOS)**: All modals delegate header rendering to UIKit's
  `UINavigationBar` inside `InfobarModalOverlayCoordinator`. Because each modal
  picks its own `UIBarButtonItem` configuration (`UIBarButtonSystemItemCancel`
  vs. custom `"Close"` text in Save Card vs. right-only `Done` in Permissions
  vs. omitting `Cancel` in Address Migration), header controls are inconsistent
  across flows. On pre-iOS 26, `InfobarModalOverlayCoordinator` configures an
  opaque `UINavigationBarAppearance` with text/flat bar items rather than
  circular glass buttons; on iOS 26+, it leaves appearance uncustomized and adds
  `kIOS26NavigationBarPadding` (`10pt`) to `modalHeightForWidth:`. The
  `LHS Title` variant is never used in Bling.

### 4. Keyboard-only scrim tap behavior and non-dismissible backdrop

- **Bling (iOS)**: In
  [infobar_modal_presentation_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/presentation/infobar_modal_presentation_controller.mm),
  the `UITapGestureRecognizer` attached to `containerView` only invokes
  `[self.presentedView endEditing:]` (with `cancelsTouchesInView = NO`) to
  dismiss an open software keyboard; tapping the dimmed scrim does **not**
  dismiss the dialog. Users must tap a header button (`Cancel` / `Close` /
  `Done`) or an action button. Additionally, `InfobarModalTransitionDriver`
  defines `InfobarModalTransitionBanner` (`InfobarExpandBannerAnimator`, marked
  with `TODO(crbug.com/40061288)` placeholder animation), while
  `InfobarModalOverlayCoordinator` always initializes the driver with
  `InfobarModalTransitionBase` (default UIKit modal animation).

### 5. Post-load container button setters in `InfobarPasswordContainerViewController`

- **Bling (iOS)**: In
  [infobar_password_container_view_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/modals/infobar_password_container_view_controller.mm),
  `setAcceptButtonText:`, `setCancelButtonText:`, and
  `setCurrentCredentialsSaved:` only store ivars read during `viewDidLoad`;
  updating them after the view loads does not update `_acceptButton` or
  `_cancelButton` unless `updateAcceptButtonEnabled:title:` is explicitly
  called. Similarly, in `InfobarSaveAddressProfileViewController`,
  `detailViewWithTitle:symbol:imageTintColorIsGrey:` passes `symbol` as a
  parameter to check non-nilness, but hardcodes `SymbolLocation` (`line 517`)
  instead of rendering the passed `symbol`—causing name, email, and phone rows
  in Update Address mode to display a location pin icon.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. Password row typography, dot count, and icon token mismatches

Figma renders the masked password value (`•••••••`, 7 dots) in
`Subhead/Subhead (Semibold)` (`15px` Semibold / `20px`) with a `14px` Medium
`eye` glyph in `#1A73E8` (`4px` gap), and the Username edit `pencil` glyph at
`14px` Semibold in `bling/sys/text/secondary` (`#0D0D0FA8`, `8px` gap). Bling's
`TableViewTextEditCell` renders `kMaskedPassword` (`••••••••`, 8 dots) in
standard `UIFontTextStyleBody` (`17pt` Regular), renders both `SymbolEditAction`
(`pencil`) and `SymbolShowAction`/`SymbolHideAction` (`eye`/`eye.slash`) at
`15pt` (`kSymbolSize`), tints the edit pencil in lighter `kGrey400Color`
(`#BDC1C6` light / `#9AA0A6` dark) inside an `18×18pt` box, and spaces all
elements with `kLabelAndFieldGap = 5pt`.

### 2. Separator inset and thickness mismatch

Figma insets every `.base.Dialog-row` bottom separator by `12px`
(`bling/shape/spacing/12`, `bling/sys/outline/separator-vibrant` `#E6E6E6`) and
keeps the header separator optional (`separator=false`). Bling table-based
modals inset separators by `16pt` (`kTableViewHorizontalSpacing`, matching cell
content margins) using `UITableView`'s `1px` physical hairline, while
`InfobarSaveAddressProfileViewController` draws manual `0.7pt` separators inset
by `60pt` (`kSeparatorInset`) in `kSeparatorColor` (`#E8EAEC` light / `#474C50`
dark) and `InfobarPermissionsTableViewController` disables separators entirely.

### 3. Google Pay vs. Google Wallet branding and tappable legal links

Figma's `gPay` toggle renders a legacy `44×19px` `Logo Gpay` asset below a plain
non-interactive `Footnote` text block. In production Bling,
`InfobarSaveCardTableViewController` renders `TableViewTextLinkItem` rows with
interactive `kBlueColor` hyperlinks (tapping a link dismisses the modal and
navigates via `OnLegalMessageLinkClicked`) and displays a `26pt`-tall multicolor
**Google Wallet** logo (`SymbolGoogleWallet` / `SymbolGoogleWalletV2`) instead
of Google Pay.

### 4. Unmodeled interactive states, validation, and dynamic resizing

Figma only models static resting rows and enabled buttons. Bling implements:

- Inline text editing with `UITextFieldViewModeWhileEditing` clear buttons,
  custom keyboard types (`UIKeyboardTypeNumberPad` for CVC), and automatic
  vertical label-over-field stacking under accessibility Dynamic Type categories
  (`TableViewTextEditCell.accessibilityConstraints`).
- Live field validation (`kRedColor` text + `SymbolErrorCircleFill` `20×20pt`
  error badge + disabled primary CTA in Save Card).
- In-button upload progress (`PrimaryButtonImageSpinner`) and confirmation
  (`PrimaryButtonImageCheckmark` with `tunedDownStyle = YES` / `kBlue100Color`
  fill and `kBlue700Color` checkmark) while locking all input fields.
- Multi-step push navigation
  (`InfobarTranslateLanguageSelectionTableViewController`) and live row
  insertion/removal (`InfobarPermissionsTableViewController` calling
  `resizeInfobarModal`).

### 5. Figma showcase vs. main vs. guidance discrepancies

- Main `Dialog` (`6027:12230`) displays two stacked buttons (`Save` +
  `Never for this site`, total height `453px`), whereas the
  `Core-components/Dialog` showcase instance (`6460:9312`, height `420px`) hides
  the secondary button to show only `Save`.
- The `🚧 Guidance/Dialog` frame (`6460:9250`) is still marked work-in-progress
  (`🚧`) with only a brief overview paragraph (no Do's/Don'ts, anatomy, or
  accessibility guidance), and its embedded illustration (`6460:9257`) shows a
  `+` icon in the top-right header FAB instead of the gear icon, a visible
  header separator, and typo copy (*"Never for this place"* instead of *"Never
  for this site"*).
- Spacing around the action stack differs slightly between Figma (`14px` H
  padding, `10px` inter-button gap, `12px` bottom padding) and Bling's Password
  and Save Card containers (`16pt` H padding, `8pt` inter-button gap, `9pt`
  top/bottom stack margin).

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- **Reserve dialogs for inspecting or confirming structured user data**: Use a
  dialog sparingly—primarily when a user needs to review, edit, or confirm
  multiple related fields (such as credentials, payment card details, saved
  addresses, language pairs, or site permissions) before committing an action.
  For simple, transient prompts, start with a non-modal message banner and open
  the dialog only when the user asks for more options or details.
- **Keep each dialog focused on a single task**: Group only the fields directly
  required to verify or modify the current record. Avoid turning a modal dialog
  into a general settings screen; link out to full settings via the top-right
  settings action when deeper configuration is needed.
- **Use a clear action hierarchy**: Present at most one prominent primary action
  at the bottom of the dialog using a concise, specific verb (such as *Save*,
  *Update*, or *Translate*), paired with an optional secondary action directly
  below it for an explicit opt-out or alternative (such as *Never for this site*
  or *No thanks*). Disable the primary action when required fields are invalid
  or unchanged.
- **Provide transparent provenance and legal context**: Place explanatory
  footnotes (such as which account data will be saved to, or required legal
  disclosures and links) immediately above the action buttons so users see where
  their data is stored before confirming.
- **Always offer an unambiguous way to close**: Provide a top-bar dismissal
  control (close, cancel, or done) so users can exit without committing changes.
  Keep header controls minimal and avoid cluttering the top bar with competing
  actions.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **Standard presentation shell**: Present all infobar modal dialogs through
  `InfobarModalOverlayCoordinator` (`InfobarModalPresentationController` +
  `UINavigationController`) rather than custom alert windows so safe-area
  clamping (`kPresentedViewMargin = 10pt`, `kPresentedViewMaxWidth = 394pt`),
  scrim animation (`kScrimBackgroundColor`), keyboard-dismissing backdrop taps,
  and iOS 26 navigation bar height padding (`kIOS26NavigationBarPadding = 10pt`)
  behave consistently across devices and orientations.
- **VoiceOver element composition & live announcements**:
  - `TableViewTextEditCell` sets
    `isAccessibilityElement = !(textFieldEnabled || identifyingIconEnabled)` so
    VoiceOver reads read-only rows as a single combined `"<label>, <value>"`
    item (redacting `secureTextEntry` values) while exposing editable text
    fields and the password reveal button individually.
  - Provide explicit accessibility labels for icon-only controls: header
    settings (`IDS_IOS_INFOBAR_MODAL_PASSWORD_SETTINGS_HINT`), password reveal
    toggle (`IDS_IOS_INFOBAR_MODAL_PASSWORD_REVEAL_PASSWORD_HINT` /
    `IDS_IOS_INFOBAR_MODAL_PASSWORD_HIDE_PASSWORD_HINT`), card brand logos
    (`logoIconDescription`), and validation errors (appended to
    `cellAccessibilityLabel` in `InfobarSaveCardTableViewController`).
  - Announce asynchronous completion states (such as card upload success in
    `InfobarSaveCardContainerViewController`) via
    `UIAccessibilityPostNotification(UIAccessibilityAnnouncementNotification, ...)`.
- **Touch targets, Dynamic Type & scrolling**:
  - Interactive trailing icons inside `TableViewTextEditCell` use
    `ExtendedTouchTargetButton` to preserve Apple HIG's `44×44pt` minimum touch
    target; `ChromeButton` (`~51pt` height) and native `UIBarButtonItem`
    controls also meet or exceed `44pt`.
  - Both `TableViewTextEditCell` and `TableViewCellContentView` subscribe to
    `UITraitPreferredContentSizeCategory` and reflow horizontally paired labels
    and values into stacked vertical layouts under accessibility Dynamic Type
    sizes, while the outer `UIScrollView` enables vertical scrolling whenever
    content exceeds the clamped modal height.
- **Keyboard & pointer support**:
  - Configure `returnKeyType` (`UIReturnKeyDone` in Password and Save Card
    modals so pressing Return resigns first responder) and appropriate
    `keyboardType` (`UIKeyboardTypeNumberPad` for CVC,
    `UITextAutocapitalizationTypeNone` for usernames).
  - Tapping outside the keyboard on the scrim calls `endEditing:` without
    discarding user edits.
  - `ChromeButton` enables `pointerInteractionEnabled = YES` with
    `CreateOpaqueButtonPointerStyleProvider()` for iPadOS trackpad hover.
  - RTL locales automatically mirror `TableViewTextEditCell` text alignment
    (`UseRTLLayout()`), `TableViewCellContentView` stacks, and `UINavigationBar`
    item placement.

### 3. Icon Usage Guidelines

- **Header navigation icons**: Use standard UIKit system bar button items
  (`UIBarButtonSystemItemCancel`, `UIBarButtonSystemItemDone`,
  `UIBarButtonSystemItemEdit`) or SF Symbols sized at `kInfobarSymbolPointSize`
  (`18pt`), such as `SymbolSettingsFilled` (`gearshape.fill`) for opening
  feature settings.
- **Inline row action & status icons**: In `TableViewTextEditCell`, rely on the
  built-in `15pt` (`kSymbolSize`) symbols—`SymbolEditAction` (`pencil`,
  `kGrey400Color`) for editable fields, `SymbolErrorCircleFill`
  (`exclamationmark.circle.fill`, `kRedColor`) for validation errors, and
  `SymbolShowAction` / `SymbolHideAction` (`eye` / `eye.slash`, `kBlueColor`)
  for toggling password visibility.
- **Leading field icons & branded marks**: When rows represent structured
  contact or payment entities, pair leading `16pt` template symbols
  (`SymbolLocation`, `SymbolPersonFill`, `SymbolMailFill`, `SymbolPhoneFill` in
  `kGrey400Color` for neutral/old values or `kBlueColor` for new/updated values)
  with a `60pt` separator inset, and render multicolor brand marks (such as
  `SymbolGoogleWallet` / `SymbolGoogleWalletV2` at `26pt` or card network issuer
  icons) without template recoloring.
