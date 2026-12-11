# Buttons Spec (Bling)

This document maps the specifications of the **Buttons** (Bling) component
across Figma and code.

______________________________________________________________________

## Overview

The **Buttons** component family provides the core interactive triggers in
Chrome for iOS (Bling) across dialogs, promos, bottom sheets, cards, and
floating actions, spanning Primary, Secondary, Tertiary, Destructive, Loading,
Confirmation, Link, and circular FAB treatments. In code, standard and small
pill buttons map to `ChromeButton` (and vertical stacks to
`ButtonStackViewController`), while link-style buttons, system action-sheet
buttons, and circular floating action buttons are built with UIKit `UIButton`
configurations or surface-specific subclasses.

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                  |
| :----------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Buttons`<br>`Buttons-small`<br>`Buttons-stack`<br>`Action-button`<br>`FAB`                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                  | `ChromeButton`<br>`ButtonStackViewController`<br>`UIButton`                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                  |
| **Source Files**   | [Figma Link: `Buttons` (`2128:5414`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2128-5414&m=dev)<br>[Figma Link: `Buttons-small` (`19985:51740`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=19985-51740&m=dev)<br>[Figma Link: `Buttons-stack` (`20748:76862`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=20748-76862&m=dev)<br>[Figma Link: `Action-button` (`3839:16469`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=3839-16469&m=dev)<br>[Figma Link: `FAB` (`20011:37878`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=20011-37878&m=dev) | [ios/chrome/common/ui/util/chrome_button.h](//src/ios/chrome/common/ui/util/chrome_button.h)<br>[ios/chrome/common/ui/util/chrome_button.mm](//src/ios/chrome/common/ui/util/chrome_button.mm)<br>[ios/chrome/common/ui/util/button_util.h](//src/ios/chrome/common/ui/util/button_util.h)<br>[ios/chrome/common/ui/util/button_util.mm](//src/ios/chrome/common/ui/util/button_util.mm)<br>[ios/chrome/common/ui/button_stack/button_stack_view_controller.h](//src/ios/chrome/common/ui/button_stack/button_stack_view_controller.h)<br>[ios/chrome/common/ui/button_stack/button_stack_view_controller.mm](//src/ios/chrome/common/ui/button_stack/button_stack_view_controller.mm)<br>[ios/chrome/common/ui/button_stack/button_stack_configuration.h](//src/ios/chrome/common/ui/button_stack/button_stack_configuration.h)<br>[ios/chrome/common/ui/button_stack/button_stack_utils.mm](//src/ios/chrome/common/ui/button_stack/button_stack_utils.mm) |

> Source page:
> [`↳ Buttons` (`4:5`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=4-5)
> — guidance and showcase canvas containing all five published button component
> sets.

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes:

- `Buttons`: `Variant` (`Primary` | `Secondary` | `Tertiary` | `Destructive` |
  `Destructive-secondary` | `Confirm-primary` | `Confirm-destructive` |
  `Loading`) × `Disabled` (`False` | `True`), plus boolean property
  `leadingIcon` (`False` | `True`). *(Note: `Confirm-primary`,
  `Confirm-destructive`, and `Loading` only define `Disabled=True` variants.)*
- `Buttons-small`: `Type` (`Primary` | `Secondary` | `Link` | `Destructive`) ×
  `Disabled` (`False` | `True`), plus boolean property `leadingIcon` (`False` |
  `True`) and text property `label`.
- `Buttons-stack`: `Variant` (`3 stacked` | `2 stacked`), plus boolean slot
  toggles `first`, `second`, `third`.
- `Action-button`: `Type` (`Primary` | `Secondary` | `Destructive` | `Disabled`)
  × `Mode` (`Light` | `Dark`), plus text property `label`. *(Note: the `Mode`
  axis is redundant and should be removed, because Figma handles light/dark
  theming through variable modes.)*
- `FAB`: `Type` (`Primary` | `Secondary` | `Tertiary` | `Destructive` |
  `Desctructive-tinted` | `Secondary-plane`) × `Disabled` (`False` | `True`),
  plus `icon` slot. *(Note: `Desctructive-tinted` has a spelling typo in
  Figma.)*

| Feature / Variant                   | Figma Component                                                          | Bling (iOS)                                                                                                                                                    |
| :---------------------------------- | :----------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Primary Style (Size M)**          | `Buttons` · `Variant=Primary`                                            | `ChromeButton` with `ChromeButtonStylePrimary`, `ChromeButtonSizeRegular` *(default size)*                                                                     |
| **Secondary Style (Size M)**        | `Buttons` · `Variant=Secondary`                                          | `ChromeButton` with `ChromeButtonStyleSecondary`, `ChromeButtonSizeRegular`                                                                                    |
| **Tertiary / Tonal Style (Size M)** | `Buttons` · `Variant=Tertiary`                                           | `ChromeButton` with `ChromeButtonStyleTertiary`, `ChromeButtonSizeRegular`                                                                                     |
| **Primary Destructive (Size M)**    | `Buttons` · `Variant=Destructive`                                        | `ChromeButton` with `ChromeButtonStylePrimaryDestructive`, `ChromeButtonSizeRegular`                                                                           |
| **Secondary Destructive (Size M)**  | `Buttons` · `Variant=Destructive-secondary`                              | `ChromeButton` with `ChromeButtonStyleSecondaryDestructive`, `ChromeButtonSizeRegular`                                                                         |
| **Loading State (Size M)**          | `Buttons` · `Variant=Loading, Disabled=True`                             | `ChromeButton` with `enabled = NO`, `primaryButtonImage = PrimaryButtonImageSpinner`, empty `title` *(driven by `ButtonStackConfiguration.loading = YES`)*     |
| **Confirm Primary (Size M)**        | `Buttons` · `Variant=Confirm-primary, Disabled=True`                     | `ChromeButton` with `ChromeButtonStylePrimary`, `enabled = NO`, `tunedDownStyle = YES`, `primaryButtonImage = PrimaryButtonImageCheckmark`                     |
| **Confirm Destructive (Size M)**    | `Buttons` · `Variant=Confirm-destructive, Disabled=True`                 | `ChromeButton` with `ChromeButtonStylePrimaryDestructive`, `enabled = NO`, `tunedDownStyle = YES`, `primaryButtonImage = PrimaryButtonImageCheckmark`          |
| **Small Size (Size S)**             | `Buttons-small` · `Type=Primary \| Secondary \| Destructive`             | `ChromeButton` with `buttonSize = ChromeButtonSizeSmall` (`ChromeButtonStylePrimary` / `Secondary` / `SecondaryDestructive`)                                   |
| **Small Link Style**                | `Buttons-small` · `Type=Link`                                            | *(Not in `ChromeButtonStyle`)* — `UIButton` with `[UIButtonConfiguration plainButtonConfiguration]` or `TransparentLinkButton`                                 |
| **Stacked Buttons (2 or 3)**        | `Buttons-stack` · `Variant=3 stacked \| 2 stacked`                       | `ButtonStackViewController` (`tertiaryActionButton`, `primaryActionButton`, `secondaryActionButton`); `PromoStyleViewController` for equally weighted stacks   |
| **Action-Sheet / Alert Button**     | `Action-button` · `Type=Primary \| Secondary \| Destructive \| Disabled` | No dedicated class; system `UIAlertAction` inside `UIAlertController` (via `ActionSheetCoordinator`) or `ChromeButton` in custom sheets                        |
| **Circular Icon FAB**               | `FAB` · `Type=Primary \| Secondary \| Tertiary \| Destructive \| ...`    | No generic shared class; ad-hoc `UIButton` with `glassButtonConfiguration` / `prominentGlassButtonConfiguration` or surface subclasses (`TabGridNewTabButton`) |
| **Leading Icon**                    | `leadingIcon=True` (`Buttons`, `Buttons-small`)                          | `ChromeButton.primaryButtonImage = PrimaryButtonImageCustom` (Primary style only) or manual `UIButtonConfiguration.image`                                      |
| **Enabled State**                   | `Disabled=False`                                                         | `button.enabled = YES` *(default)*                                                                                                                             |
| **Disabled State**                  | `Disabled=True` (`Action-button` · `Type=Disabled`)                      | `button.enabled = NO` (`kGrey400Color` bg on Primary/PrimaryDestructive + `alpha = 0.5` across all styles unless `tunedDownStyle = YES`)                       |
| **Highlighted / Pressed State**     | *(Not modeled in Figma)*                                                 | Native UIKit `UIButtonConfiguration` highlight / iOS 26 Liquid Glass press response                                                                            |
| **Focused / Pointer Hover State**   | *(Not modeled in Figma)*                                                 | UIKit Full Keyboard Access focus ring; `pointerInteractionEnabled = YES` (`CreateOpaqueButtonPointerStyleProvider()`) on iPad                                  |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

### Buttons (Size M) & Buttons-stack

| Design Attribute                          | Figma Design Token                                                                                                 | Bling (iOS)                                                                                                                                                |
| :---------------------------------------- | :----------------------------------------------------------------------------------------------------------------- | :--------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Primary Container Background**          | `bling/sys/materials/liquid-glass/light/primary-blue` (`#0077FF` tint over glass)                                  | `kBlueColor` (`#1A73E8` light / `#8AB4F8` dark) via `glassButtonConfiguration` (iOS 26.1+), `prominentGlassButtonConfiguration` tint (iOS 26.0), or plain  |
| **Primary Label Foreground**              | `bling/sys/action/primary` (`#ffffff`)                                                                             | `kSolidButtonTextColor` (`#FFFFFF` light / `#202124` dark)                                                                                                 |
| **Primary Disabled Container**            | `bling/sys/background/color/grey/450` (`#bdc1c6`) at `50%` opacity                                                 | `kGrey400Color` (`#BDC1C6` light / `#9AA0A6` dark) with `button.alpha = 0.5` (`kDisabledButtonAlpha`)                                                      |
| **Primary Disabled Label**                | `bling/sys/text/primary` (`#000000`) inside `50%` opacity container                                                | `kSolidBlackColor` (`#000000` light / `#FFFFFF` dark) with `button.alpha = 0.5`                                                                            |
| **Secondary Container Background**        | `bling/sys/materials/liquid-glass/light/clear-s` (`#333333`, `#FFFFFF`, `#F7F7F7` glass)                           | `UIColor.clearColor` on `glassButtonConfiguration` (iOS 26+ clear Liquid Glass) or `plainButtonConfiguration` (pre-iOS 26 transparent)                     |
| **Secondary Label Foreground**            | `bling/sys/text/primary` (`#000000`)                                                                               | iOS 26+: `kSolidBlackColor` (`#000000` / `#FFFFFF`)<br>Pre-iOS 26: `kBlueColor` (`#1A73E8` / `#8AB4F8`)                                                    |
| **Secondary Disabled Container**          | `bling/sys/background/state/disabled` (`#e8eaed`) + `clear-s` glass (`50%` opacity on Base)                        | `UIColor.clearColor` on glass with `button.alpha = 0.5`                                                                                                    |
| **Tertiary Container Background**         | `bling/sys/materials/liquid-glass/light/primary-blue` at `40%` opacity                                             | `kBlueHaloColor` (`#E8F0FE` light / `#8AB4F9` @ 24% dark)                                                                                                  |
| **Tertiary Label Foreground**             | `bling/sys/action/secondary` (`#1a73e8`)                                                                           | `kBlueColor` (`#1A73E8` light / `#8AB4F8` dark)                                                                                                            |
| **Destructive Container Background**      | `bling/sys/materials/liquid-glass/light/red` (`#FF0000` tint over glass)                                           | `kRedColor` → `red_600_color` (`#D93025` light / `#F28B82` dark)                                                                                           |
| **Destructive Label Foreground**          | `bling/macro/buttons/buttons-destructive-enabled-label` (`#ffffff`)                                                | `kSolidButtonTextColor` (`#FFFFFF` light / `#202124` dark)                                                                                                 |
| **Destructive-Secondary Container**       | `bling/sys/materials/liquid-glass/light/clear-s`                                                                   | `UIColor.clearColor` on `glassButtonConfiguration` (iOS 26+) or `plainButtonConfiguration` (pre-iOS 26)                                                    |
| **Destructive-Secondary Label**           | `bling/macro/buttons/buttons-destructive-secondary-label` (`#fb0000`)                                              | `kRed600Color` (`#D93025` light / `#F28B82` dark)                                                                                                          |
| **Loading Container / Spinner**           | `bling/macro/buttons/buttons-loading-bg` (`#dde0e3`) / `buttons-loading-label` (`#ffffff`, `22×22px` spinner)      | `kGrey400Color` (`#BDC1C6` / `#9AA0A6`) at `alpha = 0.5` / `UIActivityIndicatorView` tinted `kSolidButtonTextColor` (`#FFFFFF` / `#202124`)                |
| **Confirm-Primary Container / Icon**      | `bling/macro/buttons/buttons-confirm-primary-bg` (`#d6e9ff`) / `buttons-confirm-primary-label` (`#0072ff`)         | `kBlue100Color` (`#D2E3FC` / `#185ABC`) at `alpha = 1.0` / `checkmark.circle.fill` (`17pt`) tinted `kBlue700Color` (`#1967D2` / `#AECBFA`)                 |
| **Confirm-Destructive Container / Icon**  | `bling/macro/buttons/buttons-confirm-destructive-bg` (`#ffd0ce`) / `buttons-confirm-destructive-label` (`#ff090b`) | `kRed100Color` (`#FAD2CF` / `#B31412`) at `alpha = 1.0` / `checkmark.circle.fill` (`17pt`) tinted `kRed600Color` (`#D93025` / `#F28B82`)                   |
| **Typography**                            | `Body/Large (Semibold)`: `SF Pro` Semibold (`590`), `17px` / `22px`, tracking `-0.41px`                            | `UIFontTextStyleHeadline` (Dynamic Type default: SF Pro Semibold `17pt` / `~22pt`); pre-iOS 26 Secondary & SecondaryDestructive use `UIFontTextStyleBody`  |
| **Leading Icon Size & Gap**               | `Symbols/Small (Regular)`: `19px` in `20×20px` slot; gap `bling/shape/spacing/4` (`4px`)                           | Checkmark `kCheckmarkImagePointSize` (`17.0pt`); `imagePadding = kCustomImagePadding` (`4.0pt`)                                                            |
| **Height**                                | `50px` (`14px` top/bottom + `22px` line height)                                                                    | Intrinsic `~51pt` (`kButtonVerticalInsets = 14.5pt` × 2 + `~22pt` Headline line height; scales with Dynamic Type)                                          |
| **Inner Padding (Horizontal / Vertical)** | `bling/shape/spacing/20` (`20px`) / `bling/shape/spacing/14` (`14px`)                                              | Horizontal `0pt` (full-width stretched) / Vertical `kButtonVerticalInsets` (`14.5pt`)                                                                      |
| **Corner Radius**                         | `bling/shape/corner-radius/34` (`34px`) container / `fully-rounded` (`999px`) glass fill                           | iOS 26+: `UIButtonConfigurationCornerStyleCapsule`<br>Pre-iOS 26: `kPrimaryButtonCornerRadius` (`15pt`)                                                    |
| **Elevation / Shadow**                    | `Elevation/Elevation +18` (`0 2px 20px #0000000f`); `+20` (`0 0 31px #0000001f`) in `3 stacked`                    | OS-rendered Liquid Glass shadow on iOS 26+; none pre-iOS 26                                                                                                |
| **Stack Vertical Gap**                    | `bling/shape/spacing/10` (`10px`) (`Buttons-stack`)                                                                | `kButtonSpacing` (`8.0pt`) in `ButtonStackViewController`                                                                                                  |
| **Stack Width & Margins**                 | `327px` main width (`343px` on `4:5` showcase)                                                                     | `kButtonStackContentOptimalWidth` (`327pt`) portrait, `kButtonStackMargin` (`16.0pt`) min side margin, `kButtonStackBottomMargin` (`20.0pt`) bottom margin |

### Buttons-small (Size S)

| Design Attribute                  | Figma Design Token                                                                                                           | Bling (iOS)                                                                                                                      |
| :-------------------------------- | :--------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------- |
| **Primary Container / Label**     | `liquid-glass/light/primary-blue` / `bling/macro/buttons-small/buttons-small-primary-enabled-label` (`#00eeff`)              | `ChromeButton` (`ChromeButtonStylePrimary`, `ChromeButtonSizeSmall`): `kBlueColor` bg / `kSolidButtonTextColor` (`#FFFFFF`) text |
| **Primary Disabled**              | `liquid-glass/light/primary-blue` (`50%` opacity) / `buttons-small-primary-disabled-label` (`#ecf5ff`)                       | `kGrey400Color` bg / `kSolidBlackColor` text at `alpha = 0.5`                                                                    |
| **Secondary Container / Label**   | `liquid-glass/light/clear-s` / `bling/sys/action/primary-high-inverse` (`#000000`)                                           | `ChromeButton` (`ChromeButtonStyleSecondary`, `ChromeButtonSizeSmall`): clear glass bg / `kSolidBlackColor` text (iOS 26+)       |
| **Secondary Disabled**            | `bling/sys/background/color/grey/500` (`#9aa0a6` @ `20%`) + `clear-s` / `buttons-small-secondary-disabled-label` (`#e5e5e5`) | Clear glass bg / `kSolidBlackColor` text at `alpha = 0.5`                                                                        |
| **Destructive Container / Label** | `liquid-glass/light/clear-s` / `buttons-small-destructive-enabled-label` (`#fb0000`)                                         | `ChromeButton` (`ChromeButtonStyleSecondaryDestructive`, `ChromeButtonSizeSmall`): clear glass bg / `kRed600Color` (`#D93025`)   |
| **Destructive Disabled**          | `grey/500` (`#9aa0a6` @ `20%`) + `clear-s` / `buttons-small-destructive-disabled-label` (`#ececec`)                          | Clear glass bg / `kRed600Color` text at `alpha = 0.5`                                                                            |
| **Link Container / Label**        | Transparent / `bling/sys/background/iOS-system/blue-2` (`#0088ff`); disabled `50%` opacity                                   | *(No `ChromeButtonStyle`)* — `UIButton` with `plainButtonConfiguration` and `kBlueColor` (`#1A73E8`)                             |
| **Typography**                    | `Body/Large (Medium)`: `SF Pro` Medium (`510`), `17px` / `22px`, tracking `-0.41px`                                          | `UIFontTextStyleHeadline` (SF Pro Semibold `17pt` / `~22pt`)                                                                     |
| **Height & Padding (H / V)**      | `48px` height; `bling/shape/spacing/16` (`16px`) / `bling/shape/spacing/13` (`13px`); icon gap `4px`                         | `~51pt` height; `kButtonHorizontalInsetsSmall` (`20.0pt`) / `kButtonVerticalInsets` (`14.5pt`); icon gap `4.0pt`                 |
| **Corner Radius & Shadow**        | `corner-radius/34` (`34px`) / `fully-rounded` (`999px`) *(Primary Disabled glass uses `corner-radius/10`)*; `Elevation +13`  | `UIButtonConfigurationCornerStyleCapsule` (iOS 26+) / `15pt` (pre-iOS 26); OS glass shadow                                       |

### Action-button

| Design Attribute                | Figma Design Token                                                                                                          | Bling (iOS)                                                                                                   |
| :------------------------------ | :-------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------ |
| **Primary Container / Label**   | `bling/sys/background/iOS-system/blue` (`#0088ff` light / `#0091ff` dark) / `bling/ref/color/static/grey/white` (`#ffffff`) | System `UIAlertAction` (`UIAlertActionStyleDefault`) in `UIAlertController`; custom sheets use `ChromeButton` |
| **Secondary Container / Label** | `bling/sys/fills/secondary` (`#78788029` light / `#78788052` dark) / `bling/sys/vibrant/primary` (`#333333` / `#ffffff`)    | System `UIAlertAction` (`UIAlertActionStyleCancel` / default)                                                 |
| **Destructive Label**           | `bling/sys/fills/secondary` bg / `bling/sys/background/iOS-system/red` (`#ff383c` light / `#ff4245` dark)                   | System `UIAlertAction` (`UIAlertActionStyleDestructive`)                                                      |
| **Disabled Label**              | `bling/sys/fills/secondary` bg / `bling/sys/state/disabled` (`#9aa0a6` light / `#80868b` dark)                              | `UIAlertAction.enabled = NO` (OS-styled)                                                                      |
| **Typography**                  | `Body/Large (Medium)`: `SF Pro` Medium (`510`), `17px` / `22px`, tracking `-0.41px`                                         | OS-rendered `UIAlertController` action typography                                                             |
| **Dimensions & Shape**          | `48px` height (`369px` width), `16px` H / `13px` V padding, `bling/shape/corner-radius/fully-rounded` (`999px`)             | OS-rendered `UIAlertController` sheet geometry                                                                |

### FAB (Circular Icon Button)

| Design Attribute                      | Figma Design Token                                                                                                                                            | Bling (iOS)                                                                                          |
| :------------------------------------ | :------------------------------------------------------------------------------------------------------------------------------------------------------------ | :--------------------------------------------------------------------------------------------------- |
| **Size & Shape**                      | `44×44px`, `bling/shape/corner-radius/fully-rounded` (`999px`), `Elevation/Elevation +13` (`0 4px 12px #1f1f1f1f`)                                            | No shared FAB widget; e.g. `TabGridNewTabButton` uses `44pt` (`38pt` compact / `52pt` iPad), capsule |
| **Icon Size & Font**                  | `Symbols/Small (Medium)`: `19px` in `24×24px` container                                                                                                       | Surface-specific (`TabGridNewTabButton` uses `24pt` / `28pt` / `34pt` SF Symbol)                     |
| **Primary Container / Icon**          | `liquid-glass/light/primary-blue` / `bling/macro/FAB/FAB-primary-enabled-label` (`#00eeff`); Disabled `grey/450` + `#ffffff`                                  | Ad-hoc `UIButton` with `prominentGlassButtonConfiguration` or `glassButtonConfiguration`             |
| **Secondary / Secondary-plane**       | `liquid-glass/light/clear-s` (or `bling/sys/background/default/opacity` `#7878801f` for `Secondary-plane`) / `vibrant-controls/quaternary` (`#1c1c1e`)        | Ad-hoc `UIButton` with `glassButtonConfiguration`                                                    |
| **Tertiary**                          | `liquid-glass/light/clear-s` / `bling/sys/background/iOS-system/blue` (`#0088ff`)                                                                             | Ad-hoc `UIButton` with `glassButtonConfiguration`                                                    |
| **Destructive / Desctructive-tinted** | `clear-s` / `FAB-destructive-enabled-label` (`#fb3438`); tinted uses `liquid-glass/light/red` / `bling/sys/action/white` (`#ffffff`), disabled icon `#920000` | No shared implementation                                                                             |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. iOS 26 Liquid Glass vs. pre-iOS 26 branching and iOS 26.1 tint workaround

- **Figma**: Exclusively specs iOS 26 Liquid Glass pills (`34px`/`999px` radii,
  multi-layer glass blur/tint materials, and drop shadows).
- **Bling**: `ChromeButton` branches across three runtime paths in
  [chrome_button.mm](//src/ios/chrome/common/ui/util/chrome_button.mm):
  - **iOS 26.1+**: uses `glassButtonConfiguration` with an explicit
    `configuration.background.backgroundColor` (rather than
    `prominentGlassButtonConfiguration` + `tintColor`) to work around a UIKit
    text-contrast regression (b/458680641).
  - **iOS 26.0**: uses `prominentGlassButtonConfiguration` with `tintColor`
    (when enabled).
  - **Pre-iOS 26**: falls back to `plainButtonConfiguration` with
    `kPrimaryButtonCornerRadius` (`15pt`), where Secondary and Secondary
    Destructive buttons drop to `UIFontTextStyleBody` (Regular) and Secondary
    switches from black text to `kBlueColor` transparent text.

### 2. No reusable shared component for `FAB` or `Action-button`

- **Figma**: Publishes `FAB` (6 circular `44×44px` icon button types) and
  `Action-button` (`48px` full-width pill action buttons) alongside `Buttons`.
- **Bling**: `ios/chrome/common/ui/` has no shared `FAB` or `ActionButton`
  class. Surfaces build circular glass icon buttons ad-hoc (such as
  [`TabGridNewTabButton`](//src/ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_new_tab_button.mm)
  or inline `UIButtonConfiguration` builders in toolbars/headers). Action-sheet
  buttons are rendered natively by UIKit via `UIAlertController` /
  `UIAlertAction` (wrapped by
  [`ActionSheetCoordinator`](//src/ios/chrome/browser/shared/coordinator/alert/action_sheet_coordinator.h)).

### 3. Leading icon support on `ChromeButton` is limited to Primary style

- **Figma**: Exposes `leadingIcon` on every text variant of `Buttons` and
  `Buttons-small`, tinting each icon to match that variant's label color.
- **Bling**: `ChromeButton.primaryButtonImage` is documented as primary-only and
  always tints `PrimaryButtonImageCustom` with `kSolidButtonTextColor` (white in
  light mode). Callers placing icons on Secondary or Tertiary buttons (e.g.,
  `ButtonStackConfiguration.secondaryActionImage`) must mutate
  `button.configuration.image` directly and manage tinting themselves.

### 4. `Buttons-stack` spacing, slot order, and equally weighted defaults

- **Figma**: `Buttons-stack` uses `10px` vertical spacing
  (`bling/shape/spacing/10`). The main `3 stacked` variant stacks
  `Secondary → Primary → Secondary`, and `2 stacked` stacks
  `Tertiary → Tertiary`. On the `4:5` showcase, however, the "Primary +
  Secondary" example places `Secondary` above `Primary`, and "2 Tertiaries"
  shows `Tertiary` over `Secondary`.
- **Bling**: `ButtonStackViewController` uses `kButtonSpacing` (`8.0pt`) and
  arranges subviews top-to-bottom as
  `tertiaryActionButton → primaryActionButton → secondaryActionButton`. When
  only Primary and Secondary are populated, **Primary is on top** and Secondary
  is below (opposite of the Figma showcase's "Primary + Secondary" stack).
  `PromoStyleViewController` implements equally weighted stacks by setting all
  slots to `ChromeButtonStyleTertiary`.

### 5. `ChromeButtonSizeSmall` does not match `Buttons-small` geometry or variants

- **Figma**: `Buttons-small` reduces height to `48px` (`13px` vertical, `16px`
  horizontal padding), switches font weight from Semibold (`590`) to Medium
  (`510`), and includes a borderless `Link` type.
- **Bling**: `ChromeButtonSizeSmall` only changes horizontal insets from `0` to
  `20.0pt` (`kButtonHorizontalInsetsSmall`), retaining `14.5pt` vertical insets
  (`~51pt` height) and `UIFontTextStyleHeadline` (Semibold). `ChromeButtonStyle`
  has no `Link` case; link-style text buttons use plain `UIButton` or
  [`TransparentLinkButton`](//src/ios/chrome/browser/shared/ui/util/transparent_link_button.h).

### 6. Pointer interaction provider mismatch on `ChromeButton`

- `ChromeButton` unconditionally assigns
  `CreateOpaqueButtonPointerStyleProvider()` in `-initWithStyle:buttonSize:`,
  which inspects `button.backgroundColor` (nil/clear for `UIButtonConfiguration`
  and transparent Secondary buttons) and logs an error on hover rather than
  selecting opaque vs. transparent pointer styling.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. Broken cyan label/icon token (`#00eeff`) on `Buttons-small` and `FAB` Primary

Both `bling/macro/buttons-small/buttons-small-primary-enabled-label` and
`bling/macro/FAB/FAB-primary-enabled-label` resolve to `#00eeff` (bright cyan)
over `#0077FF` blue, creating a severe contrast defect in Figma. Bling uses
`kSolidButtonTextColor` (`#FFFFFF` light / `#202124` dark).

### 2. Color palette divergence (Google semantic colors vs. iOS system RGB)

Figma uses iOS system / pure RGB colors for Primary (`#0077FF` / `#0088FF`),
Destructive (`#FF0000` / `#FB0000` / `#FF383C`), Confirm Primary (`#0072ff` on
`#d6e9ff`), and Confirm Destructive (`#ff090b` on `#ffd0ce`), while mixing in
Google Blue (`#1a73e8`) on Tertiary labels. `ChromeButton` consistently uses
Chrome's semantic palette (`kBlueColor` `#1A73E8`, `kRedColor`/`kRed600Color`
`#D93025`, `kBlueHaloColor` `#E8F0FE`, `kBlue100Color` `#D2E3FC`,
`kBlue700Color` `#1967D2`, `kRed100Color` `#FAD2CF`).

### 3. Missing interactive states in Figma & opacity-only disabled styling in code

- **Figma**: Only defines Enabled (`Disabled=False`) and Disabled
  (`Disabled=True`). Pressed/highlighted, keyboard-focused, and iPad pointer
  hover states are not modeled.
- **Bling**: Relies on UIKit for press and focus visuals. For disabled
  non-primary buttons (`Secondary`, `SecondaryDestructive`, `Tertiary`),
  `ChromeButton` only sets `button.alpha = 0.5` rather than switching to Figma's
  dedicated disabled surface (`#e8eaed` / `#9aa0a6` @ 20%) and disabled label
  tokens.

### 4. Padding, height, icon size, and progress state mismatches

- **Size M**: Figma `50px` height (`14px` V / `20px` H) vs. `ChromeButton`
  `~51pt` (`14.5pt` V / `0pt` H).
- **Size S**: Figma `48px` height (`13px` V / `16px` H) vs.
  `ChromeButtonSizeSmall` `~51pt` (`14.5pt` V / `20pt` H).
- **Icon point size**: Figma uses `19px` SF Symbols (`20×20px` container in
  `Buttons`/`Buttons-small`, `24×24px` in `FAB`); `ChromeButton` renders the
  confirmation checkmark at `17.0pt` (`kCheckmarkImagePointSize`).
- **Progress states**: Figma binds `Loading`, `Confirm-primary`, and
  `Confirm-destructive` exclusively to `Disabled=True`, whereas `ChromeButton`
  allows combining `primaryButtonImage`, `enabled`, and `tunedDownStyle`
  independently (and renders a title alongside the icon unless the caller clears
  `title`).

### 5. Figma component hygiene defects

- **`Action-button` redundant `Mode` axis**: Models `Mode=Light | Dark` as a
  variant property instead of using Figma variable modes; this axis should be
  removed.
- **`FAB` typo & disabled destructive treatment**: Variant is misspelled
  `Type=Desctructive-tinted`, and its `Disabled=True` state keeps the saturated
  red fill with a dark red `#920000` icon. `Type=Secondary-plane` exists in the
  component set but is missing from the `4:5` showcase.
- **`Buttons-small` Primary Disabled radius**: The glass background layer on
  `Type=Primary, Disabled=True` binds `bling/shape/corner-radius/10` (`10px`)
  instead of `fully-rounded` (`999px`).

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- **Visual hierarchy and variant selection**:
  - **Primary**: Reserve for the single default action users are most likely to
    choose on a screen or sheet.
  - **Secondary**: Use for alternative, dismissive, or cancel actions paired
    with a primary action.
  - **Tertiary**: Use when presenting two or more equally weighted choices
    without nudging toward a single default.
  - **Destructive / Secondary Destructive**: Use for irreversible or deletion
    actions; reserve the solid red destructive style for high-emphasis confirm
    steps and secondary destructive for lower-emphasis red actions.
  - **Loading & Confirm**: Transition the primary button into a disabled loading
    spinner during asynchronous work and a tinted confirmation checkmark upon
    completion to prevent duplicate taps and preserve layout height.
- **Spacing and stacking**:
  - Include enough surrounding space so buttons are visually distinct from
    adjacent content and controls.
  - Stack up to three full-width actions vertically at the bottom of sheets and
    promos; avoid placing two primary buttons side-by-side or in the same stack.
- **Labeling**:
  - Use clear, succinct active verbs of no more than 2–3 words (e.g., "Turn on
    sync", "Save password"); avoid verbose or ambiguous copy.
  - Append a trailing ellipsis when tapping the button navigates users out of
    Chrome (e.g., "Make Default in Settings…").

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **Minimum touch target**: Apple HIG requires a `44×44pt` minimum tap target.
  `Buttons` (`~50–51pt`), `Buttons-small` (`~48–51pt`), `Action-button`
  (`48pt`), and `FAB` (`44×44pt`) all meet this threshold. For smaller custom
  icon buttons, subclass
  [`ExtendedTouchTargetButton`](//src/ios/chrome/browser/shared/ui/elements/extended_touch_target_button.h)
  (defaults to `minimumDiameter = 44`).
- **Dynamic Type**: `ChromeButton` configures
  `UIFont preferredFontForTextStyle:` (`UIFontTextStyleHeadline` /
  `UIFontTextStyleBody`) so labels scale with user font size preferences. Avoid
  constraining buttons to fixed heights that clip large accessibility text.
- **VoiceOver & state announcements**: `UIButton` exposes `.button` and
  `.notEnabled` traits automatically. Always set a descriptive
  `accessibilityLabel` on icon-only `FAB` controls. When
  `ButtonStackViewController` clears `primaryActionButton.title` for loading or
  confirmed states, ensure VoiceOver users receive clear status feedback (e.g.,
  via accessibility announcements or updated labels).
- **Keyboard & iPad pointer**: External keyboard Full Keyboard Access focuses
  `UIButton` controls natively. `ChromeButton` enables
  `pointerInteractionEnabled = YES` for iPad trackpad/mouse hover; circular FAB
  buttons should use `CreateLiftEffectCirclePointerStyleProvider()`.

### 3. Icon Usage Guidelines

- Buttons always include a text label, an SF Symbol / interface icon, or a
  combination of both so users can predict the action.
- For text buttons with a leading icon, keep icons compact (`19pt` SF Symbol in
  a `20×20pt` container in Figma; `4pt` horizontal gap via `kCustomImagePadding`
  in `ChromeButton`) and tint them to match the label foreground color.
- Use `PrimaryButtonImageSpinner` and `PrimaryButtonImageCheckmark`
  (`checkmark.circle.fill` at `17pt`) exclusively for in-place loading and
  confirmation feedback rather than custom images.
- For icon-only floating actions (`FAB`), center a single `24×24pt` symbol
  container inside a `44×44pt` circular hit target and provide an explicit
  `accessibilityLabel`.
