# Sheet Spec (Bling)

This document maps the specifications of the **Sheet** (Bling) component across
Figma and code.

______________________________________________________________________

## Overview

The **Sheet** is a modal or non-modal overlay surface that rises from the bottom
edge on iPhone or floats centered on iPad to present scoped tasks, confirmation
prompts, grouped navigation lists, or contextual controls while preserving
awareness of the underlying browser content. On iOS (Bling), Chrome presents
sheets through UIKit's `UISheetPresentationController`
(`UIModalPresentationPageSheet` and `UIModalPresentationFormSheet`), paired with
shared Bling base controllers (`ButtonStackViewController`,
`ConfirmationAlertViewController`, `BottomSheetViewController`,
`TableViewBottomSheetViewController`, and `TableViewNavigationController`)
across full-height sheets, confirmation prompts, autofill pickers, and adaptive
iOS 26 half sheets.

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                                                                                                                                                                                   | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       |
| :----------------- | :---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Iphone sheets`<br>`Ipad sheet`                                                                                                                                                                                                                                                                                   | `UISheetPresentationController`<br>`ButtonStackViewController`<br>`ConfirmationAlertViewController`<br>`BottomSheetViewController`<br>`TableViewBottomSheetViewController`<br>`TableViewNavigationController`                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     |
| **Source Files**   | [Figma Link: `Iphone sheets` (`7026:10970`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=7026-10970&m=dev)<br>[Figma Link: `Ipad sheet` (`3838:21044`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=3838-21044&m=dev) | UIKit (`UISheetPresentationController`, `UIModalPresentationPageSheet`, `UIModalPresentationFormSheet`) — [Apple UIKit Sheet Presentation](https://developer.apple.com/documentation/uikit/uisheetpresentationcontroller)<br>[ios/chrome/common/ui/button_stack/button_stack_view_controller.h](//src/ios/chrome/common/ui/button_stack/button_stack_view_controller.h)<br>[ios/chrome/common/ui/confirmation_alert/confirmation_alert_view_controller.h](//src/ios/chrome/common/ui/confirmation_alert/confirmation_alert_view_controller.h)<br>[ios/chrome/browser/shared/ui/bottom_sheet/bottom_sheet_view_controller.h](//src/ios/chrome/browser/shared/ui/bottom_sheet/bottom_sheet_view_controller.h)<br>[ios/chrome/browser/shared/ui/bottom_sheet/table_view_bottom_sheet_view_controller.h](//src/ios/chrome/browser/shared/ui/bottom_sheet/table_view_bottom_sheet_view_controller.h)<br>[ios/chrome/browser/shared/ui/table_view/table_view_navigation_controller.h](//src/ios/chrome/browser/shared/ui/table_view/table_view_navigation_controller.h) |

> Source page:
> [`Sheets` (`3809:20562`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=3809-20562)
> — documentation canvas containing showcase frames
> `Core-components/Default-sheet` (`3809:20271`),
> `Core-components/Bottom-sheets` (`3299:17632`),
> `Core-components/iPad-Page-sheet` (`3809:20563`), and hidden
> `Core-components/iPad-Form-sheet` (`6883:23572`), alongside UX guidance frames
> `Guidance/Default-sheet` (`3809:20279`), `Guidance/Bottom-sheet`
> (`3299:17567`), and `Guidance/iPad-Page-sheet` (`3809:20566`). The main
> components live in Admin Core container
> [`Sheets` (`4095:17363`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=4095-17363&m=dev),
> which also includes the internal helper component
> [`.base.section` (`19845:35881`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=19845-35881&m=dev)
> used to assemble grouped list sections inside `Type=Content-sheet`.
>
> Supporting Bling files:
> [button_stack_view_controller.mm](//src/ios/chrome/common/ui/button_stack/button_stack_view_controller.mm),
> [button_stack_configuration.h](//src/ios/chrome/common/ui/button_stack/button_stack_configuration.h),
> [button_stack_constants.mm](//src/ios/chrome/common/ui/button_stack/button_stack_constants.mm),
> [button_stack_utils.mm](//src/ios/chrome/common/ui/button_stack/button_stack_utils.mm),
> [confirmation_alert_view_controller.mm](//src/ios/chrome/common/ui/confirmation_alert/confirmation_alert_view_controller.mm),
> [confirmation_alert_constants.h](//src/ios/chrome/common/ui/confirmation_alert/confirmation_alert_constants.h),
> [bottom_sheet_view_controller.mm](//src/ios/chrome/browser/shared/ui/bottom_sheet/bottom_sheet_view_controller.mm),
> [table_view_bottom_sheet_view_controller.mm](//src/ios/chrome/browser/shared/ui/bottom_sheet/table_view_bottom_sheet_view_controller.mm),
> [table_view_bottom_sheet_view_controller+subclassing.h](//src/ios/chrome/browser/shared/ui/bottom_sheet/table_view_bottom_sheet_view_controller+subclassing.h),
> [bottom_sheet_util.mm](//src/ios/chrome/browser/shared/ui/bottom_sheet/bottom_sheet_util.mm),
> [promo_style_view_controller.h](//src/ios/chrome/common/ui/promo_style/promo_style_view_controller.h),
> [table_view_navigation_controller.mm](//src/ios/chrome/browser/shared/ui/table_view/table_view_navigation_controller.mm),
> [table_view_utils.mm](//src/ios/chrome/browser/shared/ui/table_view/table_view_utils.mm),
> [settings_navigation_controller.mm](//src/ios/chrome/browser/settings/ui_bundled/settings_navigation_controller.mm),
> [home_customization_coordinator.mm](//src/ios/chrome/browser/home_customization/coordinator/home_customization_coordinator.mm),
> [composebox_menu_coordinator.mm](//src/ios/chrome/browser/composebox/menu/coordinator/composebox_menu_coordinator.mm),
> [page_action_menu_view_controller.mm](//src/ios/chrome/browser/intelligence/page_action_menu/ui/page_action_menu_view_controller.mm),
> [wallet_reminder_notice_coordinator.mm](//src/ios/chrome/browser/autofill/wallet_reminder_notice/coordinator/wallet_reminder_notice_coordinator.mm),
> and
> [semantic_color_names.h](//src/ios/chrome/common/ui/colors/semantic_color_names.h).

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes:

- **`Iphone sheets`** (`7026:10970`, `COMPONENT_SET`): `Type` (`Default-sheet` |
  `Content-sheet` | `Glass-half-sheet`). Component properties vary by variant:
  - `Type=Default-sheet` (`19771:112179`): `toolbar` (boolean, default `true`),
    `swapPlaceholder` (instance swap for `Canvas-placeholder`).
  - `Type=Content-sheet` (`19827:61107`): `toolbar` (boolean, default `true`),
    `searchField` (boolean, default `true`), `section1` (boolean, default
    `true`), `section2` (boolean, default `true`), `stacked` (boolean, default
    `false`).
  - `Type=Glass-half-sheet` (`3838:21319`): `toolbar` (boolean, default `true`),
    `background` (boolean, default `false`), `swapPlaceholder` (instance swap
    for `Canvas-placeholder`).
- **`Ipad sheet`** (`3838:21044`, standalone `COMPONENT`): no variant axes;
  configured through boolean property `toolbar` (default `true`) and an embedded
  `Canvas-placeholder` (`19868:23092`).
- **`.base.section`** (`19845:35881`, helper `COMPONENT` in Admin Core
  `4095:17363`): no variant axes; boolean toggles `item1`–`item5` (default
  `true`) and `item6`–`item10` (default `false`) controlling grouped `List-item`
  rows inside `Type=Content-sheet`.

| Feature / Variant                       | Figma Component                                                                                                               | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                |
| :-------------------------------------- | :---------------------------------------------------------------------------------------------------------------------------- | :--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Default Full-Height Sheet (iPhone)**  | `Iphone sheets` (`Type=Default-sheet`, `19771:112179`) — showcased as `DEFAULT-SHEET`                                         | `UIModalPresentationFormSheet` or `UIModalPresentationPageSheet` with default `largeDetent` on `UISheetPresentationController`. Used across Settings ([settings_navigation_controller.mm](//src/ios/chrome/browser/settings/ui_bundled/settings_navigation_controller.mm)), Bookmarks, History, Reading List, Recent Tabs, and `PromoStyleViewController` ([promo_style_view_controller.h](//src/ios/chrome/common/ui/promo_style/promo_style_view_controller.h)).                                                                                         |
| **Grouped Content Sheet (iPhone)**      | `Iphone sheets` (`Type=Content-sheet`, `19827:61107`) with `searchField`, `section1`, `section2`                              | `TableViewNavigationController` ([table_view_navigation_controller.mm](//src/ios/chrome/browser/shared/ui/table_view/table_view_navigation_controller.mm)) wrapping `ChromeTableViewController` / `LegacyChromeTableViewController` with `ChromeTableViewStyle()` (`UITableViewStyleInsetGrouped`, falling back to `UITableViewStyleGrouped` at Accessibility Dynamic Type on iPhone), optional `UISearchController`, and `kGroupedPrimaryBackgroundColor`.                                                                                                |
| **Stacked Sheet Appearance**            | `Iphone sheets` (`Type=Content-sheet`, `stacked=true`) renders a recessed top `Overlay` card                                  | Handled automatically by UIKit whenever a second modal sheet (`UIModalPresentationPageSheet` / `UIModalPresentationFormSheet`) is presented over an existing sheet; no explicit property is set in Bling code.                                                                                                                                                                                                                                                                                                                                             |
| **Liquid Glass Half / Inspector Sheet** | `Iphone sheets` (`Type=Glass-half-sheet`, `3838:21319`) — showcased as `INSPECTOR`                                            | On iOS 26+, UIKit renders a translucent Liquid Glass floating half sheet automatically for medium/custom detents when the content view uses `[UIColor clearColor]` (e.g., [home_customization_coordinator.mm](//src/ios/chrome/browser/home_customization/coordinator/home_customization_coordinator.mm), [home_customization_background_color_picker_view_controller.mm](//src/ios/chrome/browser/home_customization/ui/home_customization_background_color_picker_view_controller.mm)).                                                                  |
| **Modal Bottom Sheet (Prompt / CTA)**   | Showcase `Core-components/Bottom-sheets` (`3299:17636`, `3299:17638`) — legacy `Bottom Sheet`                                 | `BottomSheetViewController` ([bottom_sheet_view_controller.mm](//src/ios/chrome/browser/shared/ui/bottom_sheet/bottom_sheet_view_controller.mm)) subclassing `ConfirmationAlertViewController` → `ButtonStackViewController`: `UIModalPresentationPageSheet`, custom content-fitting detent (`preferredHeightForContent`), `expandBottomSheet`, and up to three stacked `ChromeButton` actions (`tertiaryActionButton`, `primaryActionButton`, `secondaryActionButton`).                                                                                   |
| **Table / Picker Bottom Sheet**         | *(Not modeled as a distinct bottom-sheet variant; `Type=Content-sheet` is a grouped nav sheet)*                               | `TableViewBottomSheetViewController` ([table_view_bottom_sheet_view_controller.mm](//src/ios/chrome/browser/shared/ui/bottom_sheet/table_view_bottom_sheet_view_controller.mm)) subclassing `BottomSheetViewController`: embeds a `UITableView` in `underTitleView` with `2.5` initially visible rows (`customMinimizedDetent`) expanding to full height (`customDetent`) or `largeDetent`, checkmark row selection, and responsive action margins.                                                                                                        |
| **Non-Modal Bottom Sheet**              | Showcase `Core-components/Bottom-sheets` (`3299:17637`, `3299:17639`) — legacy without scrim                                  | Configured via `UISheetPresentationController.largestUndimmedDetentIdentifier` so users can interact with the parent view while the sheet is onscreen (e.g., [home_customization_coordinator.mm](//src/ios/chrome/browser/home_customization/coordinator/home_customization_coordinator.mm), [lens_overlay_bottom_sheet_detents_interactor.mm](//src/ios/chrome/browser/lens_overlay/model/lens_overlay_bottom_sheet_detents_interactor.mm)). Not built into `BottomSheetViewController`.                                                                  |
| **iPad Page / Form Sheet**              | `Ipad sheet` (`3838:21044`) — showcased as `PAGE SHEET` (`iPad-Form-sheet` frame is hidden)                                   | `UIModalPresentationFormSheet` (used by Settings, Bookmarks, History, Reading List, Recent Tabs, Home Customization, and Add Credit Card) or `UIModalPresentationPageSheet` (`BottomSheetViewController`). UIKit sizes Form/Page sheets automatically on iPad unless `preferredContentSize` or `widthFollowsPreferredContentSizeWhenEdgeAttached` is set.                                                                                                                                                                                                  |
| **Navigation Controls / Toolbar**       | `toolbar` boolean (`true`/`false`) toggling `Navigation-Controls` (grabber + leading/trailing FABs + centered title/subtitle) | Provided by wrapping the sheet controller in a `UINavigationController` (or `TableViewNavigationController` / `SettingsNavigationController`) with `UIBarButtonItem`s and `navigationItem.title` / `subtitle`. Standalone `BottomSheetViewController` / `ConfirmationAlertViewController` sheets omit a navigation bar unless explicitly wrapped.                                                                                                                                                                                                          |
| **Grabber Indicator**                   | Embedded inside `Navigation-Controls` on all four main variants (`toolbar=true`)                                              | Controlled independently by `UISheetPresentationController.prefersGrabberVisible` (defaults to `NO`). `BottomSheetViewController` leaves it `NO`; feature coordinators opt in per surface (e.g., [popup_menu_coordinator.mm](//src/ios/chrome/browser/popup_menu/coordinator/popup_menu_coordinator.mm), [composebox_menu_coordinator.mm](//src/ios/chrome/browser/composebox/menu/coordinator/composebox_menu_coordinator.mm), [send_tab_to_self_coordinator.mm](//src/ios/chrome/browser/send_tab_to_self/coordinator/send_tab_to_self_coordinator.mm)). |
| **Custom Detent & Clamping**            | *(Fixed canvas heights per variant; no detent tokens)*                                                                        | `ButtonStackViewController.preferredHeightDetent` clamps custom height to `[25%, 75%]` of `maximumDetentValue` in iPhone portrait (inactive in other size classes). `BottomSheetViewController` fits `preferredHeightForContent` (clamped on expand). `TableViewBottomSheetViewController` pairs minimized (`2.5` rows) and expanded/large detents.                                                                                                                                                                                                        |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

| Design Attribute                           | Figma Design Token (`Iphone sheets` `7026:10970` & `Ipad sheet` `3838:21044`)                                                                                                                                                                                                                                                                                                                                                                                                                   | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                          |
| :----------------------------------------- | :---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Default Sheet Background**               | `Default-sheet`: `bling/sys/background/grouped/primary-elevated` (`#FFFFFF`)<br>`Ipad sheet`: `bling/sys/background/default/primary` (`#FFFFFF`)                                                                                                                                                                                                                                                                                                                                                | `ButtonStackViewController` / `ConfirmationAlertViewController`: `kPrimaryBackgroundColor` ([primary_background_color.colorset](//src/ios/chrome/common/ui/colors/resources/Assets.xcassets/primary_background_color.colorset/Contents.json): `#FFFFFF` light / `#202124` dark, Display P3). Overridable via `ConfirmationAlertViewController.mainBackgroundColor`.                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                  |
| **Content Sheet Background**               | `Content-sheet` container: `bling/sys/background/grouped/primary` (`#F1F3F4`)<br>`.base.section` card: `bling/sys/background/grouped/secondary` (`#FFFFFF`)                                                                                                                                                                                                                                                                                                                                     | `TableViewNavigationController` / `SettingsNavigationController` / `LegacyChromeTableViewController`: `kGroupedPrimaryBackgroundColor` (`#F1F3F4` light / `#202124` dark) for canvas; cells sit on `kGroupedSecondaryBackgroundColor` (`#FFFFFF` light / `#353739` dark).                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                            |
| **Glass Half Sheet Material**              | `Glass-half-sheet`: `Liquid-glass-m` (`Glass/Regular/Light`, radius `20`, `bling/sys/materials/liquid-glass/light/regular` `#262626` + `#F5F5F599`, `backdrop-blur 40px`); optional `BG` layer (`background=true`) in `bling/macro/sheets/glass-half-sheet-bg` (`#3C404366`)                                                                                                                                                                                                                    | On iOS 26+, UIKit provides native Liquid Glass sheet material automatically when `view.backgroundColor = [UIColor clearColor]` (e.g., [home_customization_coordinator.mm](//src/ios/chrome/browser/home_customization/coordinator/home_customization_coordinator.mm)); pre-iOS 26 falls back to opaque `kGroupedPrimaryBackgroundColor` or `kPrimaryBackgroundColor`.                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                |
| **Corner Radius (iPhone & iPad)**          | `Default-sheet` & `Content-sheet`: top-left / top-right `bling/shape/corner-radius/38` (`38px`)<br>`Glass-half-sheet`: all 4 corners `bling/shape/corner-radius/34` (`34px`)<br>`Ipad sheet`: all 4 corners `bling/shape/corner-radius/38` (`38px`)<br>Legacy bottom-sheet showcase: top `16px`                                                                                                                                                                                                 | **iOS 26+**: `BottomSheetViewController` omits `preferredCornerRadius` (`UISheetPresentationControllerAutomaticDimension`) so UIKit applies the system iOS 26 sheet radius; some coordinators set `38pt` ([composebox_menu_coordinator.mm](//src/ios/chrome/browser/composebox/menu/coordinator/composebox_menu_coordinator.mm), [wallet_reminder_notice_coordinator.mm](//src/ios/chrome/browser/autofill/wallet_reminder_notice/coordinator/wallet_reminder_notice_coordinator.mm)), `30pt` ([home_customization_coordinator.mm](//src/ios/chrome/browser/home_customization/coordinator/home_customization_coordinator.mm)), or `28pt` ([page_action_menu_view_controller.mm](//src/ios/chrome/browser/intelligence/page_action_menu/ui/page_action_menu_view_controller.mm)).<br>**Pre-iOS 26**: `kHalfSheetCornerRadius = 20pt` in `BottomSheetViewController` (and `13pt`–`20pt` across feature coordinators). |
| **Sheet Elevation / Shadow**               | `Default-sheet`, `Content-sheet`, `Ipad sheet`: `Elevation/Elevation +19` (`offset (0, 15)`, blur `75px`, spread `0`, `bling/elevation/+ 19/Key/Color` `#0000002E`)<br>`Glass-half-sheet`: inner blur shadow (`20px`, `bling/sys/materials/liquid-glass/light/shadow-m` `#000000`)                                                                                                                                                                                                              | Rendered natively by UIKit's `UISheetPresentationController` chrome; Bling does not apply custom `CALayer` drop shadows to sheet containers.                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                         |
| **Modal Dimming Scrim / Stack Overlay**    | Legacy modal bottom-sheet showcase: `bling/sys/overlays/scrim` (`#00000033`)<br>`Content-sheet` `stacked=true`: `bling/ref/color/materials/basic/overlay-light` (`#00000033`), `343px` wide (`16px` side inset), `38px` top radius, `10px` peek height                                                                                                                                                                                                                                          | Managed natively by UIKit (`UISheetPresentationController`). Dimming is suppressed up to `largestUndimmedDetentIdentifier` for non-modal sheets; stacked sheet card scaling/recession is system-controlled.                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                          |
| **Dimensions (Width & Height)**            | `Default-sheet`: `375×812px`<br>`Content-sheet`: `375×580px`<br>`Glass-half-sheet`: `359×386px` (`6px` outer horizontal/bottom padding via `bling/shape/spacing/6`)<br>`Ipad sheet`: `723×736px` (`min 500×300px`, `max 936×736px`; showcase stretched to `936×736px`)                                                                                                                                                                                                                          | **iPhone**: Full screen width (`UIModalPresentationPageSheet` / `FormSheet`), or inset floating margin managed by iOS 26 for half sheets. Custom detent heights resolved dynamically: `ButtonStackViewController` clamps `preferredHeightDetent` to `[25%, 75%]` of `maximumDetentValue` (`kMinDetentMultiplier = 0.25`, `kMaxDetentMultiplier = 0.75`); `BottomSheetViewController` fits `preferredHeightForContent`; `TableViewBottomSheetViewController` shows `2.5` rows minimized (`75pt` estimated row height) or full height up to `maximumDetentValue`.<br>**iPad**: System Form Sheet (`UIModalPresentationFormSheet`) or Page Sheet (`UIModalPresentationPageSheet`) sizing unless `preferredContentSize` is specified.                                                                                                                                                                                    |
| **Grabber Indicator**                      | `36×5px` pill (`bling/shape/corner-radius/fully-rounded` `999px`), fill `bling/sys/fills/primary` (`#78787833`), centered inside `16px`-tall container with `5px` top padding (`bling/shape/spacing/5`)                                                                                                                                                                                                                                                                                         | Rendered natively by UIKit when `UISheetPresentationController.prefersGrabberVisible = YES` (standard UIKit `36×5pt` system grabber capsule; default is `NO`).                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       |
| **Navigation Bar & Header Controls**       | `Navigation-Controls`: `16px` grabber + `44px` title/controls row + `10px` bottom padding (`70px` total), `16px` horizontal padding (`bling/shape/spacing/16`). Leading/trailing `44×44px` circular Liquid Glass FABs (`Elevation +13`, `24×24px` icon container, `Symbols/Small (Medium)` `19px`/`22px`, leading `bling/sys/vibrant-controls/quaternary` `#1C1C1E`, trailing `bling/sys/materials/liquid-glass/light/primary-blue` + `bling/macro/FAB/FAB-primary-enabled-label`).             | System `UINavigationBar` inside `UINavigationController` / `TableViewNavigationController` / `SettingsNavigationController` (`prefersLargeTitles = YES` on grouped navigation sheets; iOS 26 automatically styles `UIBarButtonItem`s with Liquid Glass capsules). Standalone `ConfirmationAlertViewController` / `BottomSheetViewController` sheets have no top navigation bar unless wrapped.                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       |
| **Header Title & Subtitle Typography**     | Nav Title: `Headline/Headline (Semibold)` (`SF Pro` Semibold `590`, `17px`/`22px`, `-0.4px` tracking), `bling/sys/text/primary` (`#000000`)<br>Nav Subtitle: `Caption/Caption 1 (Semibold)` (`SF Pro` Semibold `590`, `12px`/`16px`, `+0.07px` tracking), `bling/sys/vibrant/secondary` (`#999999`)                                                                                                                                                                                             | **Navigation sheet**: System `UINavigationBar` inline (`Headline` `17pt` Semibold) or Large Title (`34pt` Bold), `kTextPrimaryColor`.<br>**Confirmation / Bottom sheet (`ConfirmationAlertViewController`)**: Title defaults to `UIFontTextStyleTitle1` (`28pt` Bold, `kTextPrimaryColor`); optional secondary title `UIFontTextStyleTitle2` (`22pt` Regular, `kTextPrimaryColor`); subtitle defaults to `UIFontTextStyleBody` (`17pt` Regular, `kTextSecondaryColor`: `#0D0D0F` at `66%` light / `#EBEBF5` at `60%` dark).                                                                                                                                                                                                                                                                                                                                                                                          |
| **Grouped Section & Search Bar**           | `Content-sheet` search bar: `bling/sys/background/default/quaternary` (`#DDE0E1`), `999px` pill, `8px` padding, `Body/Large (Medium)` (`17px`/`22px`, `bling/sys/text/level-8` `#7C7E82`), container padding `8px` top / `16px` sides & bottom.<br>`.base.section`: `16px` H / `20px` V outer padding, `26px` card corner radius (`bling/shape/corner-radius/26`), `52px` min row height, `Body/Large (Regular)` (`17px`/`22px`, `#000000`), `bling/sys/outline/separator-vibrant` (`#E6E6E6`). | **Navigation table sheets**: `UISearchController` in `navigationItem.searchController`; `UITableViewStyleInsetGrouped` (`kChromeTableViewCellHeight = 52pt`, `kTableViewHorizontalSpacing = 16pt`, `kTableViewSeparatorInsetWithIcon = 60pt`, system iOS 26 grouped section corner radius, `kSeparatorColor` `#E8EAEC` light / `#474C50` dark).<br>**`TableViewBottomSheetViewController`**: `UITableViewStylePlain` with `kTableViewCornerRadius = 10pt`, `kTableViewEstimatedRowHeight = 75pt`, `kTableViewHorizontalSpacing = 16pt` separator inset.                                                                                                                                                                                                                                                                                                                                                              |
| **Content Margins & Button Stack Spacing** | `Default-sheet` / `Content-sheet`: `14px` bottom padding (`bling/shape/spacing/14`)<br>`Ipad sheet`: `16px` bottom padding (`bling/shape/spacing/16`)<br>`Glass-half-sheet`: `6px` outer inset (`bling/shape/spacing/6`), `0px` inner bottom padding                                                                                                                                                                                                                                            | `ButtonStackViewController`: `kButtonStackMargin = 16pt` minimum side margin (`kButtonStackContentOptimalWidth = 327pt`, or `90%` compact / `80%` regular width guide in [button_stack_utils.mm](//src/ios/chrome/common/ui/button_stack/button_stack_utils.mm)); `kButtonSpacing = 8pt` between action buttons; `kButtonStackBottomMargin = 20pt` (`0pt` pre-iOS 26 when secondary button visible); `kContentViewBottomInset = 20pt`; `kGradientHeight = 30pt` scroll fade.<br>`ConfirmationAlertViewController`: `kStackViewSpacing = 8pt`, `kStackViewSpacingAfterIllustration = 27pt`, favicon frame `60×60pt` (`13pt` radius, `30pt` favicon, `24pt` badge).<br>`TableViewBottomSheetViewController`: `24pt` compact / `64pt` regular×regular button horizontal margins.                                                                                                                                        |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. Fragmented sheet presentation and inconsistent corner radii across Bling

- **Figma**: Standardizes iOS 26 sheet radii on `38px`
  (`bling/shape/corner-radius/38`) for `Default-sheet`, `Content-sheet`, and
  `Ipad sheet`, and `34px` (`bling/shape/corner-radius/34`) for floating
  `Glass-half-sheet`.
- **Bling (iOS)**: There is no single shared sheet presentation helper that
  enforces consistent sheet chrome. `BottomSheetViewController` sets
  `kHalfSheetCornerRadius = 20pt` pre-iOS 26 and omits `preferredCornerRadius`
  on iOS 26+ (relying on UIKit's automatic radius), while individual feature
  coordinators hardcode divergent radii directly on
  `UISheetPresentationController` — including `38pt`
  ([composebox_menu_coordinator.mm](//src/ios/chrome/browser/composebox/menu/coordinator/composebox_menu_coordinator.mm),
  [wallet_reminder_notice_coordinator.mm](//src/ios/chrome/browser/autofill/wallet_reminder_notice/coordinator/wallet_reminder_notice_coordinator.mm)),
  `30pt`
  ([home_customization_coordinator.mm](//src/ios/chrome/browser/home_customization/coordinator/home_customization_coordinator.mm)),
  `28pt` on iOS 26 / `20pt` pre-iOS 26
  ([page_action_menu_view_controller.mm](//src/ios/chrome/browser/intelligence/page_action_menu/ui/page_action_menu_view_controller.mm)),
  `16pt`
  ([gemini_first_run_page_view_controller.mm](//src/ios/chrome/browser/intelligence/bwg/first_run/ui/gemini_first_run_page_view_controller.mm)),
  `14pt`
  ([lens_overlay_results_page_presenter.mm](//src/ios/chrome/browser/lens_overlay/ui/lens_overlay_results_page_presenter.mm)),
  and `13pt`
  ([unit_conversion_coordinator.mm](//src/ios/chrome/browser/unit_conversion/ui_bundled/unit_conversion_coordinator.mm)).

### 2. Liquid Glass half sheets require opt-in `clearColor` and are unsupported in `BottomSheetViewController`

- **Figma**: `Type=Glass-half-sheet` (`3838:21319`) models an iOS 26 floating
  translucent glass half sheet (`Liquid-glass-m`, `34px` corners, `6px` edge
  inset) with an optional dimmed backing (`background=true`).
- **Bling (iOS)**: `ButtonStackViewController` and
  `ConfirmationAlertViewController` unconditionally set
  `self.view.backgroundColor = [UIColor colorNamed:kPrimaryBackgroundColor]` in
  `viewDidLoad`, making all `BottomSheetViewController` and
  `TableViewBottomSheetViewController` sheets opaque rather than translucent
  Liquid Glass on iOS 26. Only newer feature surfaces that bypass
  `BottomSheetViewController` and explicitly set
  `view.backgroundColor = [UIColor clearColor]` behind `@available(iOS 26, *)`
  (such as
  [home_customization_coordinator.mm](//src/ios/chrome/browser/home_customization/coordinator/home_customization_coordinator.mm))
  get native iOS 26 Liquid Glass sheet translucency.

### 3. Grabber visibility is coupled to the header in Figma but opt-in and off by default in Bling

- **Figma**: Every main sheet variant (`Default-sheet`, `Content-sheet`,
  `Glass-half-sheet`, `Ipad sheet`) includes the `36×5px` `Grabber` inside
  `Navigation-Controls` whenever `toolbar=true`, with no independent grabber
  toggle on the sheet component.
- **Bling (iOS)**: UIKit decouples
  `UISheetPresentationController.prefersGrabberVisible` from `UINavigationBar`
  and defaults it to `NO`. Neither `BottomSheetViewController`,
  `TableViewBottomSheetViewController`, `TableViewNavigationController`, nor
  `SettingsNavigationController` enables the grabber; callers must opt in
  explicitly on `sheetPresentationController` (and several multi-detent or
  resizable sheets omit it).

### 4. Non-modal bottom sheets are not supported by shared `BottomSheetViewController`

- **Figma**: `Guidance/Bottom-sheet` (`3299:17567`) and
  `Core-components/Bottom-sheets` (`3299:17632`) treat Modal and Nonmodal bottom
  sheets as first-class peer variants.
- **Bling (iOS)**: `BottomSheetViewController` does not expose
  `largestUndimmedDetentIdentifier` or a non-modal configuration, and
  `TableViewBottomSheetViewController` forces
  `self.view.accessibilityViewIsModal = YES`. Features that need non-modal
  sheets (such as
  [home_customization_coordinator.mm](//src/ios/chrome/browser/home_customization/coordinator/home_customization_coordinator.mm)
  and
  [lens_overlay_bottom_sheet_detents_interactor.mm](//src/ios/chrome/browser/lens_overlay/model/lens_overlay_bottom_sheet_detents_interactor.mm))
  build directly on `UISheetPresentationController` instead of the shared base
  class.

### 5. Detent calculation, VoiceOver scoping, and Dynamic Type behavior vary across sheet base classes

- **Bling (iOS)**:
  - `ButtonStackViewController.preferredHeightDetent` clamps to `[25%, 75%]` of
    `maximumDetentValue` and returns
    `UISheetPresentationControllerDetentInactive` outside iPhone portrait,
    requiring callers to pair it with `largeDetent`.
  - `BottomSheetViewController` uses an unclamped `preferredHeightForContent`
    custom detent on initial load (only clamping to `maximumDetentValue` in
    `expandBottomSheet`), whereas `TableViewBottomSheetViewController` computes
    a `2.5`-row minimized detent plus a clamped full-height detent by mocking
    cell heights.
  - `TableViewBottomSheetViewController` embeds a `UITableViewStylePlain` table
    with a legacy `10pt` corner radius (`kTableViewCornerRadius`) rather than
    matching Figma's `26px` `.base.section` grouped card radius or iOS 26
    `UITableViewStyleInsetGrouped` styling.
  - VoiceOver modal isolation on partial-height sheets has known UIKit/Bling
    edge cases requiring explicit window/container `accessibilityViewIsModal`
    workarounds (see `scopeVoiceOverToReminderNoticeSheet` and
    `TODO(crbug.com/576780746)` in
    [wallet_reminder_notice_coordinator.mm](//src/ios/chrome/browser/autofill/wallet_reminder_notice/coordinator/wallet_reminder_notice_coordinator.mm)).

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. Stale legacy instances on `Core-components/Bottom-sheets` vs. updated Admin Core main components

The documentation canvas `Sheets` (`3809:20562`) has drifted from the Admin Core
main components (`4095:17363`):

- `Core-components/Bottom-sheets` (`3299:17632`) still displays four legacy
  `Bottom & Default sheets/Bottom Sheet` instances (`3299:17636`–`3299:17639`)
  with `16px` top corners, a hardcoded home-indicator footer, an explicit
  `#00000033` scrim layer, and no grabber — none of which exist in the updated
  iOS 26 `Iphone sheets` (`7026:10970`) main set.
- `Type=Content-sheet` (`19827:61107`) is present in `Iphone sheets`
  (`7026:10970`) but is not showcased anywhere on the `Sheets` (`3809:20562`)
  documentation page.
- `Core-components/iPad-Form-sheet` (`6883:23572`) is hidden (`hidden="true"`),
  leaving only `Ipad sheet` (`3838:21044`) showcased as `PAGE SHEET` — even
  though Bling presents most iPad navigation sheets (Settings, Bookmarks,
  History, Reading List, Recent Tabs) with `UIModalPresentationFormSheet`.

### 2. Unmodeled `ButtonStackViewController` / `ConfirmationAlertViewController` anatomy and states

Figma models sheets purely as empty placeholder canvases (`Default-sheet`,
`Glass-half-sheet`, `Ipad sheet`) or grouped list rows (`Content-sheet`), with
no sheet-level model for Bling's most common bottom-sheet pattern:

- Scrollable hero image / shadowed favicon card (`60×60pt`, `13pt` radius,
  optional `24pt` green checkmark badge) + bold `Title1` headline + `Body`
  subtitle + `underTitleView` (`UITableView` or custom content).
- Fixed bottom `UIStackView` with up to three `ChromeButton` actions, `30pt`
  `CAGradientLayer` fade mask when content is scrollable (`showsGradientView`),
  and mutually exclusive `isLoading` (spinner) / `isConfirmed` (checkmark)
  button progress states that disable sibling actions.

### 3. Figma navigation bar FABs and token anomalies

- In all four main Figma components, the trailing navigation button inside
  `Navigation-Controls` binds its `+` glyph color to
  `bling/macro/FAB/FAB-primary-enabled-label` (resolved as `#00EEFF` cyan over
  `#0077FF` blue in Light mode, rather than white `#FFFFFF`), and both leading
  and trailing buttons use placeholder `"plus"` icons inside `44×44px` Liquid
  Glass circles. Real Bling sheets render standard UIKit `UIBarButtonItem`s
  (e.g., *Cancel*, *Done*, *Close*, or Back chevron) styled automatically by
  UIKit on iOS 26.
- `Type=Glass-half-sheet` (`3838:21319`) carries a copy-pasted component
  description from `Default-sheet` (*"The default sheet is the most common
  surface found on Bling..."*) pointing to `Guidance/Default-sheet`
  (`3809:20279`) instead of bottom/inspector sheet guidance.

### 4. Interactive transitions, gesture dismissal, and orientation states not modeled in Figma

Figma shows only static resting frames. Bling sheets implement interactive
detent dragging, swipe-to-dismiss (`UIAdaptivePresentationControllerDelegate` /
`presentationControllerDidDismiss:`),
`prefersScrollingExpandsWhenScrolledToEdge`, landscape/compact-height edge
attachment (`prefersEdgeAttachedInCompactHeight`), automatic image hiding in
compact vertical size classes
(`ConfirmationAlertViewController.alwaysShowImage`), scroll-indicator flashing
on appear, and iOS 26 `viewIsAppearing:` detent invalidation when embedded in a
navigation controller.

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- **Choose the right sheet style for the task**: Use a default full-height sheet
  for rich, self-contained tasks outside the main browsing flow (such as
  settings, bookmarks, or history). Use a bottom sheet or half sheet for
  focused, scoped tasks closely tied to the current page (such as autofill
  selection, confirmation prompts, or quick page customization).
- **Modal vs. non-modal presentation**: Use a modal sheet with background
  dimming when the user must complete or dismiss a targeted prompt before
  returning to the page. Use a non-modal sheet when users need to see and
  directly manipulate the underlying view while the sheet stays open (for
  example, previewing live visual customization or interacting with page
  results).
- **Organize content into focused sections and shallow hierarchies**: Group
  related items into distinct sections (with or without section headings), keep
  each screen focused on a single task, and limit nested drill-down subpages to
  fewer than three levels so users do not lose their place.
- **Support natural resizing and dismissal**: When a sheet supports multiple
  heights, show the top grabber indicator so users immediately recognize that it
  can be dragged between resting heights or swiped down to dismiss. Always
  provide an explicit close or cancel control in addition to swipe-to-dismiss.
- **Keep bottom-sheet prompts scannable**: Limit confirmation sheets to a clear
  headline, concise body copy, and a small stack of distinct actions (primary
  commitment action plus optional secondary dismissal or tertiary info action)
  so the key decision remains visible without excessive scrolling.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **Native UIKit presentation**: Always present sheets via standard
  `UIModalPresentationPageSheet` or `UIModalPresentationFormSheet` and configure
  `UISheetPresentationController` (`detents`, `prefersGrabberVisible`,
  `largestUndimmedDetentIdentifier`, `prefersEdgeAttachedInCompactHeight`)
  rather than building custom sliding container views. Avoid hardcoding
  `preferredCornerRadius` on iOS 26+ unless design explicitly requires a custom
  override, so sheets inherit the system corner geometry and Liquid Glass
  transitions.
- **Dismissal & hardware keyboard shortcuts**: Navigation sheets such as
  `SettingsNavigationController` override `canBecomeFirstResponder` (`YES`),
  register `UIKeyCommand.cr_close` (`Esc` / `Cmd+W`) in `keyCommands`, and
  implement `accessibilityPerformEscape` (two-finger Z-scrub in VoiceOver to pop
  or close the sheet). Ensure custom modal sheets and
  `BottomSheetViewController` subclasses expose a clear dismiss action and
  handle `UIAdaptivePresentationControllerDelegate`
  (`presentationControllerDidDismiss:`) for swipe dismissal.
- **VoiceOver focus & modal containment**: Set `accessibilityViewIsModal = YES`
  on modal sheets (as in `TableViewBottomSheetViewController` and
  `WalletReminderNoticeCoordinator`) and post
  `UIAccessibilityScreenChangedNotification` to the sheet title when needed so
  VoiceOver does not leak onto obscured background content. For non-modal sheets
  (`largestUndimmedDetentIdentifier`), keep background content accessible while
  the sheet rests at an undimmed detent.
- **Dynamic Type & scrollability**: Embed sheet bodies in a `UIScrollView` or
  `UITableView` (`ButtonStackViewController` provides a built-in scroll view
  with a `30pt` bottom fade mask above fixed action buttons), register for
  `UITraitPreferredContentSizeCategory` changes to invalidate or recompute
  custom detents, and rely on `ChromeTableViewStyle()` to switch from
  `UITableViewStyleInsetGrouped` to `UITableViewStyleGrouped` at Accessibility
  text sizes on iPhone.
- **RTL & iPad adaptation**: Use Auto Layout `leadingAnchor`/`trailingAnchor`
  and `AddButtonStackContentWidthLayoutGuide` (which constrains content to
  `327pt` optimal width in iPhone portrait and `80%`–`90%` width on iPad and
  landscape) so sheets mirror cleanly in RTL locales and adapt across Split View
  and iPad multitasking sizes.

### 3. Icon Usage Guidelines

- **Navigation bar actions**: Use standard UIKit `UIBarButtonItem` text labels
  (*Cancel*, *Done*) or SF Symbols (`xmark`, `plus`, `ellipsis`) at standard
  navigation bar symbol sizing; on iOS 26+, UIKit wraps bar button items in
  Liquid Glass containers automatically without custom FAB subviews.
- **Confirmation & bottom-sheet hero imagery**: Supply vector illustrations or
  SF Symbols via `ConfirmationAlertViewController.image`, providing an
  `imageViewAccessibilityLabel` when the graphic conveys meaning (omit it when
  purely decorative). For site-specific prompts (such as password or payment
  autofill), enable `imageEnclosedWithShadowAndBadge` or
  `imageEnclosedWithShadowWithoutBadge` to render the `30pt` favicon inside the
  standardized `60×60pt` (`13pt` radius) elevated card with an optional `24pt`
  `checkmark.circle.fill` badge tinted in `kGreenColor`.
- **Grouped list rows inside sheets**: Follow `ListItems_Spec.md` conventions —
  `30×30pt` leading icon slots (`kTableViewIconImageSize`) with
  `kTableViewSeparatorInsetWithIcon` (`60pt`) separator alignment and monochrome
  or semantic SF Symbols.
