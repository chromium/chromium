# Snackbar Spec (Bling)

This document maps the specifications of the **Snackbar** (Bling) component
across Figma and code.

______________________________________________________________________

## Overview

The **Snackbar** is a transient, non-blocking notification bar anchored at the
bottom of the screen to deliver brief feedback, confirmations, or alerts about
app processes, modeled in Figma with optional leading avatar, description text,
and trailing action button or Google logo variants. On iOS (Bling), Chrome
implements this custom UIKit component with `SnackbarView` backed by
`SnackbarMessage` and `SnackbarMessageAction` data models and orchestrated by
`SnackbarCoordinator` over `ChromeOverlayWindow`, supporting inverted
system-chrome translucency, responsive compact/regular sizing, keyboard
avoidance, timed auto-dismissal, and VoiceOver announcements.

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                                                                                                                                                                                           | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                    |
| :----------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Snackbar`<br>`.base.Snackbar-trailing`                                                                                                                                                                                                                                                                                   | `SnackbarView`<br>`SnackbarMessage`<br>`SnackbarMessageAction`<br>`SnackbarCoordinator`                                                                                                                                                                                                                                                                                                                                                                                                                                                                        |
| **Source Files**   | [Figma Link: `Snackbar` (`2169:5258`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2169-5258&m=dev)<br>[Figma Link: `.base.Snackbar-trailing` (`26763:11881`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=26763-11881&m=dev) | [ios/chrome/browser/snackbar/ui_bundled/ui/snackbar_view.h](//src/ios/chrome/browser/snackbar/ui_bundled/ui/snackbar_view.h)<br>[ios/chrome/browser/shared/public/snackbar/snackbar_message.h](//src/ios/chrome/browser/shared/public/snackbar/snackbar_message.h)<br>[ios/chrome/browser/shared/public/snackbar/snackbar_message_action.h](//src/ios/chrome/browser/shared/public/snackbar/snackbar_message_action.h)<br>[ios/chrome/browser/snackbar/ui_bundled/snackbar_coordinator.h](//src/ios/chrome/browser/snackbar/ui_bundled/snackbar_coordinator.h) |

> Source page:
> [Snackbars (`2169:5418`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2169-5418)
> (contains showcase frame `Core-components/Snackbar` `2169:5450` and
> `Guidance/Snackbar` `2220:5663`). The main components live in the Admin Core
> container
> [Snackbar (`4095:14785`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=4095-14785&m=dev).
>
> Related Bling implementations, delegates & callers:
> [snackbar_view.mm](//src/ios/chrome/browser/snackbar/ui_bundled/ui/snackbar_view.mm),
> [snackbar_view_delegate.h](//src/ios/chrome/browser/snackbar/ui_bundled/ui/snackbar_view_delegate.h),
> [snackbar_message.mm](//src/ios/chrome/browser/shared/public/snackbar/snackbar_message.mm),
> [snackbar_message_action.mm](//src/ios/chrome/browser/shared/public/snackbar/snackbar_message_action.mm),
> [snackbar_constants.h](//src/ios/chrome/browser/shared/public/snackbar/snackbar_constants.h),
> [snackbar_constants.mm](//src/ios/chrome/browser/shared/public/snackbar/snackbar_constants.mm),
> [snackbar_coordinator.mm](//src/ios/chrome/browser/snackbar/ui_bundled/snackbar_coordinator.mm),
> [snackbar_coordinator_delegate.h](//src/ios/chrome/browser/snackbar/ui_bundled/snackbar_coordinator_delegate.h),
> [snackbar_commands.h](//src/ios/chrome/browser/shared/public/commands/snackbar_commands.h),
> and
> [identity_snackbar_utils.mm](//src/ios/chrome/browser/shared/ui/util/identity_snackbar/identity_snackbar_utils.mm).

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes:

- **`Snackbar`** (`2169:5258`, standalone component): no variant axes; component
  properties `avatar` (boolean, default `false`), `showDescription` (boolean,
  default `false`), `trailing` (boolean, default `true`), `title` (text, default
  `"Title"`), and `description` (text, default `"Description"`).
- **`.base.Snackbar-trailing`** (`26763:11881`, component set — 2 variants):
  `Variant` (`Google Logo` | `Button`).

| Feature / Variant                                                                 | Figma Component                                                                                                                                                                 | Bling (iOS)                                                                                                                                                                                                                                                                                                       |
| :-------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | :---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Text-only snackbar**                                                            | `Snackbar` (`avatar=false`, `showDescription=false`, `trailing=false`) — showcased as `TEXT` (`2220:4749`)                                                                      | `SnackbarMessage` with `title` only (`subtitle`, `secondarySubtitle`, `leadingAccessoryImage`, `trailingAccessoryImage`, and `action` all `nil`)                                                                                                                                                                  |
| **Snackbar with action button**                                                   | `Snackbar` (`avatar=false`, `showDescription=false`, `trailing=true`) + `.base.Snackbar-trailing` (`Variant=Button`, `26882:11275`) — showcased as `BUTTON` (`26976:11760`)     | `SnackbarMessage` with `action` (`SnackbarMessageAction` with `title`, `handler`, and optional `accessibilityLabel` / `accessibilityHint`); renders `_button` via `UIButtonConfiguration filledButtonConfiguration`                                                                                               |
| **Sign-in / Identity snackbar (avatar + description + trailing icon)**            | `Snackbar` (`avatar=true`, `showDescription=true`, `trailing=true`) + `.base.Snackbar-trailing` (`Variant=Google Logo`, `26763:11936`) — showcased as `SIGN IN` (`26874:12251`) | `CreateIdentitySnackbarMessage(...)` (`identity_snackbar_utils.mm`): sets `title`, `subtitle` (email), `leadingAccessoryImage` (`IdentityAvatarSize::Regular`) with `roundLeadingAccessoryView = YES`, and `trailingAccessoryImage` (`GWithPointSize(SuperGSize::k24pt)`) with `roundTrailingAccessoryView = YES` |
| **Enterprise / managed identity snackbar (secondary subtitle + enterprise icon)** | *(Not modeled in Figma — only 1 `Detail` line and `Variant=Google Logo`)*                                                                                                       | `CreateIdentitySnackbarMessage(...)` on managed accounts: sets `secondarySubtitle` on compact width (third line inside `_textStackView`) and `trailingAccessoryImage = GetEnterpriseIcon()` (`SymbolEnterprise`, `24pt`, tinted `kTextSecondaryColor`)                                                            |
| **Arbitrary leading / trailing accessory image (rounded or unrounded)**           | `avatar=true` (circular `32px` image only); trailing only offers `Google Logo` or `Button`                                                                                      | `SnackbarMessage.leadingAccessoryImage` + `roundLeadingAccessoryView` (`BOOL`, defaults to `NO`); `trailingAccessoryImage` + `roundTrailingAccessoryView` (`BOOL`, defaults to `NO`). Mutually exclusive with `action` (`CHECK(!_button \|\| !_trailingAccessoryView)`)                                           |
| **Subtitle / description line**                                                   | `showDescription=true` (`Detail` layer, single-line ellipsis)                                                                                                                   | `SnackbarMessage.subtitle` (`_subtitleLabel`, `numberOfLines = 1`, `NSLineBreakByTruncatingTail`)                                                                                                                                                                                                                 |
| **Secondary subtitle (3rd text row)**                                             | *(Not modeled in Figma)*                                                                                                                                                        | `SnackbarMessage.secondarySubtitle` (second `UILabel` via `createSubtitleLabelWithText:`, `numberOfLines = 1`, `NSLineBreakByTruncatingTail`)                                                                                                                                                                     |
| **Responsive compact vs. regular width**                                          | *(Not modeled in Figma — fixed `360px` width)*                                                                                                                                  | `IsCompactWidth(self)`: pins to safe-area leading/trailing edges with margin (`4pt` ChromeNextIa / `8pt` Legacy); regular width (iPad / iPhone landscape): horizontally centered with `288pt` min and `568pt` max width                                                                                           |
| **Action button pressed / highlighted state**                                     | *(Not modeled in Figma)*                                                                                                                                                        | Native UIKit `UIButtonConfiguration` (`filledButtonConfiguration`) press highlight                                                                                                                                                                                                                                |
| **Tap-to-dismiss interaction**                                                    | *(Not modeled in Figma)*                                                                                                                                                        | `UITapGestureRecognizer` on `SnackbarView` (excludes `_button` via `gestureRecognizer:shouldReceiveTouch:`) requests animated dismissal                                                                                                                                                                           |
| **Haptic notification variant**                                                   | *(Not modeled in Figma)*                                                                                                                                                        | `[SnackbarCommands showSnackbarMessage:withHapticType:]` calls `TriggerHapticFeedbackForNotification(type)` on presentation                                                                                                                                                                                       |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

Values verified in `snackbar_view.mm`, `snackbar_constants.h`,
`layout_constants.mm`, `identity_snackbar_utils.mm`, and
`ios/chrome/common/ui/colors/resources/Assets.xcassets/` are marked ✓ (match) or
⚠ (mismatch). Note that `SnackbarView` explicitly inverts its
`overrideUserInterfaceStyle` relative to the window (Dark style in Light app
mode; Light style in Dark app mode), so dynamic color assets resolve in the
inverted appearance.

| Design Attribute                                         | Figma Design Token                                                                                                                                                                                                                                                             | Bling (iOS)                                                                                                                                                                                                                                                                                  |
| :------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Container Surface / Material**                         | `Materials` (`3237:3218`) using `bling/sys/materials/standard/dark/chrome-inverse`: `backdrop-blur-[16px]` over layered `bling/ref/color/materials/chrome/light-1-34%` (`#7c7c7c`) + `bling/ref/color/materials/chrome/dark_70%` (`#1c1c1cb2`)                                 | `UIVisualEffectView` with `UIBlurEffectStyleSystemChromeMaterial` under inverted `overrideUserInterfaceStyle` (Dark chrome material in Light app mode; Light chrome material in Dark app mode) ✓                                                                                             |
| **Title Text Color**                                     | `bling/sys/text/primary-inverse` (`#ffffff` Light mode)                                                                                                                                                                                                                        | `kTextPrimaryColor` (`text_primary_color.colorset`: Display P3 `#000000` Light / `#FFFFFF` Dark) under inverted style → `#FFFFFF` in Light app mode, `#000000` in Dark app mode ✓                                                                                                            |
| **Subtitle / Secondary Subtitle Text Color**             | `bling/sys/text/secondary-inverse` (`#ebebf599` Light mode)                                                                                                                                                                                                                    | `kTextSecondaryColor` (`text_secondary_color.colorset`: Display P3 `#0D0D0F` at `66%` Light / `#EBEBF5` at `60%` Dark) under inverted style → `#EBEBF599` in Light app mode, `#0D0D0FA8` in Dark app mode ✓                                                                                  |
| **Action Button Background Fill**                        | `bling/sys/background/default/primary-inverse` (`#202124` in Figma Light mode) at `opacity-10` (`rgba(32, 33, 36, 0.10)`)                                                                                                                                                      | `[UIColor colorNamed:kInvertedPrimaryBackgroundColor]` (`#202124` Light / `#FFFFFF` Dark) at `kButtonBackgroundAlpha = 0.1` — under `SnackbarView`'s inverted `overrideUserInterfaceStyle`, double-inverts to `#FFFFFF` at `10%` in Light app mode and `#202124` at `10%` in Dark app mode ⚠ |
| **Action Button Text Color**                             | `bling/sys/text/primary-inverse` (`#ffffff` Light mode)                                                                                                                                                                                                                        | `kTextPrimaryColor` under inverted style → `#FFFFFF` in Light app mode, `#000000` in Dark app mode ✓                                                                                                                                                                                         |
| **Title Typography**                                     | `Footnote/Footnote (Regular)` — `SF Pro` Regular (`400`), `13px` (`bling/font/font-size/footnote/footnote`), line height `18px`, tracking `-0.08px`, wraps (`numberOfLines` unconstrained in main)                                                                             | `[UIFont preferredFontForTextStyle:UIFontTextStyleFootnote]` (`13pt` Regular / `18pt` line height at default Dynamic Type Large, `numberOfLines = 0`, `NSLineBreakByTruncatingTail`) ✓                                                                                                       |
| **Subtitle / Secondary Subtitle Typography**             | `Footnote/Footnote (Regular)` — `SF Pro` Regular (`400`), `13px`, line height `18px`, tracking `-0.08px`, single-line truncated (`whitespace-nowrap text-ellipsis`)                                                                                                            | `[UIFont preferredFontForTextStyle:UIFontTextStyleFootnote]` (`13pt` Regular / `18pt` line height at default Dynamic Type Large, `numberOfLines = 1`, `NSLineBreakByTruncatingTail`) ✓                                                                                                       |
| **Action Button Typography**                             | `Body/Medium (Semibold)` — `SF Pro` Semibold (`590`), `15px` (`bling/font/font-size/body/body-medium`), line height `20px`, tracking `-0.31px`                                                                                                                                 | `PreferredFontForTextStyle(UIFontTextStyleSubheadline, UIFontWeightSemibold)` (`15pt` Semibold / `20pt` line height at default Dynamic Type Large) ✓                                                                                                                                         |
| **Container Corner Radius**                              | `bling/shape/corner-radius/16` (`16px`; inner `.Materials-mode-options` uses `bling/shape/corner-radius/12` clipped to `16px`)                                                                                                                                                 | **ChromeNextIa (default, `kChromeNextIa` enabled by default)**: `kAppBarCornerRadius - kSnackbarMarginNext` = `22 - 4 = 18pt` ⚠<br>**Legacy (`!IsChromeNextIaEnabled()`)**: `kSnackbarCornerRadius = 16pt` ✓                                                                                 |
| **Action Button Corner Radius**                          | `bling/shape/corner-radius/13` (`13px`)                                                                                                                                                                                                                                        | **ChromeNextIa (default)**: `_contentView.layer.cornerRadius - kButtonMargin` = `18 - 6 = 12pt` ⚠<br>**Legacy**: `kButtonCornerRadius = 13pt` ✓                                                                                                                                              |
| **Container Width**                                      | Fixed `360px`                                                                                                                                                                                                                                                                  | **Compact width**: full safe-area width minus `2 × margin` (`4pt` ChromeNextIa / `8pt` Legacy)<br>**Regular width**: centered, `kSnackbarMinWidthRegular = 288pt` to `kSnackbarMaxWidthRegular = 568pt` ⚠                                                                                    |
| **Container Minimum Height**                             | `min-h-[48px]` (`48px` text-only, `50px` with button, `66px` with description)                                                                                                                                                                                                 | **ChromeNextIa (default)**: `>= 2 * cornerRadius = 36pt` explicit floor; single-line text resolves to `50pt` (`16 + 18 + 16`), title + subtitle to `70pt` (`16 + 18 + 2 + 18 + 16`) ⚠<br>**Legacy**: no explicit floor (driven by `16pt` vertical padding → `50pt` single-line)              |
| **Container Leading Padding**                            | `bling/shape/spacing/15` (`15px`; plus `1px` `Avatar` wrapper padding = `16px` to avatar image)                                                                                                                                                                                | `kHorizontalPadding = 16pt` ⚠ (`15px` vs `16pt` for text-only; `16px` ✓ for avatar)                                                                                                                                                                                                          |
| **Container Trailing Padding (Text-Only)**               | `bling/shape/spacing/7` (`7px`) + `Text` `pr-8` (`8px`) = `15px`                                                                                                                                                                                                               | `kHorizontalPadding = 16pt` ⚠                                                                                                                                                                                                                                                                |
| **Action Button Outer Margin (Top / Bottom / Trailing)** | `bling/shape/spacing/7` (`7px`)                                                                                                                                                                                                                                                | `kButtonMargin = 6pt` ⚠                                                                                                                                                                                                                                                                      |
| **Action Button Internal Padding & Min Height**          | `px-[12px]` (`bling/shape/spacing/12`), `min-h-[36px]`, stretches to container height                                                                                                                                                                                          | `UIButtonConfiguration filledButtonConfiguration` default content insets (`7pt` vertical / `12pt` horizontal), stretches vertically (`top/bottom = 6pt`) → `38pt` tall on single-line snackbar ⚠                                                                                             |
| **Text Stack Vertical Padding**                          | Container `py-[7px]` + `Text` `py-[8px]` = `15px` top & bottom                                                                                                                                                                                                                 | `kVerticalPadding = 16pt` (`>= 16pt` top & bottom) ⚠                                                                                                                                                                                                                                         |
| **Title-to-Subtitle Spacing**                            | `0px` (no gap inside `Text` column)                                                                                                                                                                                                                                            | `kTextSpacing = 2pt` (`_textStackView.spacing`) ⚠                                                                                                                                                                                                                                            |
| **Inter-Item Horizontal Spacing**                        | Container `gap-[15px]`: Avatar ↔ Text = `1 + 15 = 16px`; Text ↔ Button = `8 + 15 = 23px`; Text ↔ Google Logo = `8 + 15 + 15 = 38px`                                                                                                                                            | `kInterItemSpacing = 16pt` between `_leadingAccessoryView` ↔ `_textStackView` ✓ and `_textStackView` ↔ `_button` / `_trailingAccessoryView` ⚠ (`23px`/`38px` vs `16pt` / `20pt` to centered `24pt` logo)                                                                                     |
| **Leading Avatar / Accessory Size**                      | `32px × 32px` circular `Image` inside `34px × 32px` `Avatar` wrapper (`px-[1px]`)                                                                                                                                                                                              | `kAccessoryViewSize = 32pt × 32pt` (`cornerRadius = 16pt` when `roundLeadingAccessoryView = YES`, `UIViewContentModeCenter`) ✓ (note: identity snackbar passes `40pt` `IdentityAvatarSize::Regular`)                                                                                         |
| **Trailing Icon Slot & Glyph Size**                      | `.base.Snackbar-trailing` (`Variant=Google Logo`): `24px × 24px` Google G logo with `px-[15px]` (`54px` wide) and `py-[5px]` (`34px` tall) → `22px` from snackbar trailing edge                                                                                                | `_trailingAccessoryView` `32pt × 32pt` (`kAccessoryViewSize`) inset `16pt` from trailing edge; identity snackbar passes `24pt` `GWithPointSize(SuperGSize::k24pt)` or `24pt` `SymbolEnterprise` centered inside `32pt` → `20pt` from trailing edge ⚠                                         |
| **Outer Safe-Area & Keyboard Offsets**                   | *(Not modeled in Figma)*                                                                                                                                                                                                                                                       | Safe-area bottom/horizontal margin: `kSnackbarMarginNext = 4pt` (ChromeNextIa default) / `kSnackbarMarginLegacy = 8pt` (Legacy), plus caller `bottomOffset`; above keyboard: `kKeyboardOffset = 10pt`                                                                                        |
| **Drop Shadow / Elevation**                              | Main `Snackbar` (`2169:5258`): **None**<br>Showcase instances (`2220:4749`, `26976:11760`, `26874:12251`): `Elevation/Elevation +5` — Key `(0, 4px)` blur `4px` spread `0` + Ambient `(0, 8px)` blur `12px` spread `6px`, color `bling/ref/color/iOS/grey-3-35%` (`#3c3c433d`) | **None** — no `CALayer` shadow configured on `SnackbarView` or `_contentView` (`_contentView.clipsToBounds = YES`) ⚠                                                                                                                                                                         |
| **Display & Animation Durations**                        | *(Not modeled in Figma)*                                                                                                                                                                                                                                                       | Default display duration: `kSnackbarMessageDuration = 4.0s` (configurable via `SnackbarMessage.duration`); slide-up / slide-down + fade animation: `kSnackbarAnimationDuration = 0.8s` (skipped when Reduce Motion is enabled)                                                               |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. Double-inverted action button pill color vs. Figma Light mode

- **Figma (`.base.Snackbar-trailing`, `27512:18101`)**: Binds the action button
  `BG` layer to `bling/sys/background/default/primary-inverse` at `10%` opacity.
  In Figma Light mode, that resolves to `#202124` at `10%` alpha — producing a
  **darker** tinted pill on top of the dark translucent snackbar.
- **Bling (`snackbar_view.mm`)**: `SnackbarView` sets
  `self.overrideUserInterfaceStyle = UIUserInterfaceStyleDark` when the app is
  in Light mode (and `UIUserInterfaceStyleLight` in Dark mode), and then sets
  `config.baseBackgroundColor` to
  `[[UIColor colorNamed:kInvertedPrimaryBackgroundColor] colorWithAlphaComponent:0.1]`.
  Because `inverted_primary_background_color.colorset` is `#FFFFFF` in Dark
  appearance and `#202124` in Light appearance, the two inversions cancel out:
  Bling renders a **white `10%`** (lighter) pill in Light app mode and a
  **`#202124` `10%`** (darker) pill in Dark app mode — the inverse of Figma's
  Light-mode visual treatment.

### 2. ChromeNextIa (`kChromeNextIa`) radius & capsule geometry drift from Figma

- **Figma**: Hardcodes `16px` container corner radius
  (`bling/shape/corner-radius/16`) and `13px` button corner radius
  (`bling/shape/corner-radius/13`).
- **Bling (`snackbar_view.mm`, `features.mm`, `layout_constants.mm`)**:
  `kChromeNextIa` is `FEATURE_ENABLED_BY_DEFAULT`, so shipped Bling computes
  container radius dynamically as `kAppBarCornerRadius - kSnackbarMarginNext`
  (`22 - 4 = 18pt`), button radius as `18 - 6 = 12pt`, outer safe-area margin as
  `4pt` (down from `8pt` legacy), and adds a `>= 2 * cornerRadius` (`36pt`)
  height floor. Only the legacy (`!IsChromeNextIaEnabled()`) branch matches
  Figma's `16pt` / `13pt` radii.

### 3. Missing elevation / drop shadow in Bling (and main vs. showcase split in Figma)

- **Figma**: The three showcase instances on `Core-components/Snackbar`
  (`2169:5450`) apply `Elevation/Elevation +5` (dual Key + Ambient drop
  shadows), whereas the main `Snackbar` component (`2169:5258`) omits the shadow
  effect altogether.
- **Bling (`snackbar_view.mm`)**: Renders **no drop shadow** on either
  `SnackbarView` or `_contentView` (and `_contentView.clipsToBounds = YES` would
  clip any shadow attached directly to `_contentView`). Against similarly toned
  web content or dark toolbars, the translucent snackbar relies solely on the
  inverted blur contrast for edge separation.

### 4. Leading avatar center-cropping (`40pt` asset inside `32pt` `UIViewContentModeCenter` view)

- **Figma**: Renders a `32px × 32px` circular avatar scaled cleanly to its
  frame.
- **Bling (`snackbar_view.mm`, `identity_snackbar_utils.mm`,
  `signin_util.mm`)**: `SnackbarView` pins `_leadingAccessoryView` to
  `32pt × 32pt` (`kAccessoryViewSize`) with
  `contentMode = UIViewContentModeCenter` and `clipsToBounds = YES`. Meanwhile,
  `CreateIdentitySnackbarMessageWithCustomTitle` fetches
  `IdentityAvatarSize::Regular`, which `signin_util.mm` defines as
  `40pt × 40pt`. Because `UIViewContentModeCenter` does not scale images down, a
  `40pt` avatar is center-cropped by `4pt` on every edge inside the `32pt`
  circle (using `IdentityAvatarSize::SmallSize` = `32pt` or
  `UIViewContentModeScaleAspectFill` would prevent cropping).

### 5. `completionHandler` always receives `NO` even on user-initiated dismissal

- **API contract (`snackbar_message.h`, `snackbar_commands.h`)**: Documents
  `completionHandler(BOOL)` as passing `YES` when dismissal was triggered by a
  user action (tapping the action button or snackbar) and `NO` otherwise.
- **Bling (`snackbar_coordinator.mm`)**: Both `snackbarViewDidTapActionButton:`
  and `snackbarViewDidRequestDismissal:` forward to `dismissSnackbar:animated:`,
  which unconditionally invokes `_snackbarView.message.completionHandler(NO)`.
  Callers cannot distinguish user-triggered dismissals from timeouts or
  programmatic replacements via the boolean parameter.

### 6. No persistent / indefinite snackbar mode and no queue

- **Figma (`Guidance/Snackbar`, `2220:5669`)**: States snackbars *"Can disappear
  on their own or remain on screen until the user takes action."*
- **Bling (`snackbar_view.mm`, `snackbar_coordinator.mm`)**:
  - `SnackbarMessage.duration` defaults to `4.0s` (`kSnackbarMessageDuration`),
    and `scheduleDismissal` always schedules a `dispatch_after` timer unless
    `UIAccessibilityIsVoiceOverRunning()` is `YES` (a `duration` of `0`
    dismisses immediately). There is no API flag for an indefinite/sticky
    snackbar.
  - `SnackbarCoordinator` holds a single `_snackbarView` pointer and immediately
    dismisses any visible snackbar (without animation) when a new one is
    requested, rather than queuing back-to-back messages.

### 7. VoiceOver announcement omits `subtitle` and `secondarySubtitle`

- **Bling (`snackbar_view.mm`)**: `postAccessibilityAnnouncement` constructs its
  high-priority `UIAccessibilityAnnouncementNotification` string exclusively
  from `_message.title` and `_message.action` (`title` / `accessibilityLabel`),
  omitting `_message.subtitle` and `_message.secondarySubtitle`. For identity
  and enterprise snackbars, VoiceOver users do not hear the signed-in email
  address or managed-account notice automatically unless they manually explore
  the snackbar on screen.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. Padding, spacing, and height drift

- **Container padding**: Figma uses `15px` leading / `7px` top, bottom, and
  trailing (plus `8px` internal `Text` vertical/trailing padding → `15px` around
  text), whereas Bling uses `16pt` (`kHorizontalPadding` / `kVerticalPadding`)
  around text and accessories and `6pt` (`kButtonMargin`) around `_button`.
- **Inter-item horizontal gaps**: Figma creates a `23px` gap between text and
  the action button (`8px` `Text` right padding + `15px` container gap) and a
  `38px` gap between text and the Google G logo (`8px + 15px + 15px`), whereas
  Bling uses a uniform `16pt` (`kInterItemSpacing`) gap (`20pt` to the visible
  `24pt` glyph centered inside `_trailingAccessoryView`).
- **Title-to-subtitle spacing**: `0px` in Figma vs. `2pt` (`kTextSpacing`) in
  Bling.
- **Rendered heights**: Single-line text-only is `48px` in Figma vs. `50pt` in
  Bling; title + description is `66px` in Figma vs. `70pt` in Bling.

### 2. Bling features not modeled in Figma

- **Enterprise / managed identity configuration**: `secondarySubtitle` (3rd text
  row on compact screens) and the tinted `SymbolEnterprise` trailing icon have
  no Figma representation.
- **Unrounded accessory images & arbitrary trailing icons**: `SnackbarMessage`
  supports arbitrary `UIImage` accessories with independent
  `roundLeadingAccessoryView` / `roundTrailingAccessoryView` booleans, whereas
  Figma only models a circular `avatar` and a fixed `Google Logo` trailing
  variant.
- **Responsive regular-width layout**: Centered `288pt`–`568pt` sizing on iPad
  and iPhone landscape is not shown in Figma (fixed `360px`).
- **Keyboard avoidance & haptic feedback**: Automatic `10pt` lift above
  `keyboardLayoutGuide` and `UINotificationFeedbackType` haptics are code-only.
- **Interactive states & gestures**: Pressed/highlighted button state,
  tap-to-dismiss, and the `0.8s` slide/fade animation are not modeled in Figma.
  (Conversely, swipe-to-dismiss is implemented in neither Figma nor Bling.)

### 3. Figma component & guidance authoring inconsistencies

- **Shadow applied only on showcase instances**: `Elevation/Elevation +5` is
  applied as an override on the three `Core-components/Snackbar` showcase
  instances (`2220:4749`, `26976:11760`, `26874:12251`) but is absent from the
  main `Snackbar` component (`2169:5258`).
- **Mismatched inner material radius**: Inside `Snackbar`, the nested
  `.Materials-mode-options` layer (`I26763:11211;27050:24846`) uses
  `bling/shape/corner-radius/12` (`12px`) inside a `16px` clipped `Materials`
  frame.
- **Outdated guidance illustrations & badge icon**: The screenshots inside
  `Guidance/Snackbar` (`2220:5663`) depict legacy Material 2 dark rectangular
  snackbars (flat dark grey, sharp corners, uppercase/unfilled text actions)
  rather than the rounded translucent Bling snackbar, and the `Don't` badge
  (`2220:5692`) erroneously renders a `check` icon instead of a close/cross
  icon.
- **Minor dead code in `snackbar_view.mm`**: `createSubtitleLabelWithText:` sets
  `label.isAccessibilityElement = NO`, which is immediately overwritten to `YES`
  at both call sites (`_subtitleLabel` and `secondarySubtitleLabel`).

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- **Use sparingly for non-blocking feedback**: Show a snackbar only when there
  is no other visible onscreen feedback confirming that an operation completed,
  or to communicate a brief, recoverable error. Snackbars must never interrupt
  or block the user's current task.
- **Match the three primary use cases**:
  - **Feedback**: Communicate the result of an action (e.g., an item saved or
    moved).
  - **Confirmation**: Confirm a completed user action or account switch (e.g.,
    settings saved or signed-in identity changed).
  - **Alerts**: Surface brief, non-critical status updates that do not require a
    modal decision.
- **Keep copy short and plain**: Aim for a single concise line of text, wrapping
  to two lines only when necessary on narrow mobile screens. Avoid stylized
  text, rich formatting, or inline links inside the message — if an action or
  destination is needed, provide a single trailing action button instead (or use
  a more prominent component such as a banner or dialog).
- **Limit to one trailing element**: Pair a message with either a single short
  action button (such as Undo, Edit, or Retry) or a trailing brand/status icon —
  never both at the same time.
- **Avoid stacking**: Present at most one snackbar at a time at the bottom edge
  of the viewport, positioned cleanly above the bottom toolbar and on-screen
  keyboard.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **VoiceOver element hierarchy & announcements**: `_contentView` sets
  `isAccessibilityElement = NO` so VoiceOver navigates individual children
  (`_titleLabel`, `_subtitleLabel`, `secondarySubtitleLabel`, and `_button`,
  each with stable `kSnackbar*AccessibilityId` identifiers). On presentation
  completion under VoiceOver, `SnackbarView` posts a
  `UIAccessibilityPriorityHigh` `UIAccessibilityAnnouncementNotification`
  combining `_message.title` and the action's `accessibilityLabel` (falling back
  to `title`). Because `subtitle` and `secondarySubtitle` are not currently
  appended to that announcement, ensure critical context is captured in `title`
  (or update `postAccessibilityAnnouncement` to include subtitles).
- **Assistive technology auto-dismissal**: `scheduleDismissal` suppresses the
  `4.0s` auto-dismiss timer when `UIAccessibilityIsVoiceOverRunning()` is `YES`,
  allowing VoiceOver users to explore and activate the button at their own pace
  before dismissing via tap or action. Note that `SnackbarView` does not
  currently check `UIAccessibilityIsSwitchControlRunning()`; interactive
  snackbars should be careful not to rely on time-limited actions for Switch
  Control users.
- **Reduce Motion**: `presentAnimated:completion:` and
  `dismissAnimated:completion:` check `UIAccessibilityIsReduceMotionEnabled()`
  and skip the `0.8s` vertical slide-and-fade animation when enabled.
- **Dynamic Type**: Title, subtitle, secondary subtitle
  (`UIFontTextStyleFootnote`), and action button
  (`PreferredFontForTextStyle(UIFontTextStyleSubheadline, UIFontWeightSemibold)`)
  all scale automatically with system Dynamic Type. Because `_titleLabel` uses
  `numberOfLines = 0` while subtitles use `numberOfLines = 1`, verify that
  essential identifiers remain legible at accessibility text sizes.
- **Touch targets & non-blocking hit-testing**: `pointInside:withEvent:`
  restricts hit-testing strictly to `_contentView.frame` so touches outside the
  snackbar pass straight through to underlying chrome and web content. On a
  single-line snackbar, `_button` stretches to `38pt` height (`50pt - 2 × 6pt`),
  which is slightly below Apple HIG's `44pt` touch-target guideline; ensure
  multi-word or frequently tapped actions remain easy to hit (and note that
  `_button` does not currently enable `pointerInteractionEnabled` for iPad
  trackpad hover).
- **Keyboard avoidance & RTL**: `_contentView.bottomAnchor` automatically clears
  `self.keyboardLayoutGuide.topAnchor` by `10pt` (`kKeyboardOffset`) at higher
  priority than `_bottomConstraint`, or callers can dismiss the keyboard first
  via `showSnackbarMessageAfterDismissingKeyboard:`. All horizontal constraints
  use `leadingAnchor` / `trailingAnchor`, mirroring automatically in RTL
  locales.
- **Haptics**: Use `showSnackbarMessage:withHapticType:` sparingly when tactile
  confirmation reinforces an important state change (such as an error or
  completion feedback).

### 3. Icon Usage Guidelines

- **Leading accessory (`leadingAccessoryImage`)**: Reserved primarily for user
  identity avatars (`roundLeadingAccessoryView = YES`) rendered inside a
  `32pt × 32pt` circular slot. Because `_leadingAccessoryView` uses
  `UIViewContentModeCenter`, supply a `32pt` asset (e.g.,
  `IdentityAvatarSize::SmallSize`) rather than `40pt`
  (`IdentityAvatarSize::Regular`) to avoid center-cropping the avatar edge.
- **Trailing accessory (`trailingAccessoryImage`)**: Mutually exclusive with
  `SnackbarMessage.action` (enforced by
  `CHECK(!_button || !_trailingAccessoryView)`). Used for the `24pt` branded
  multicolor Google G logo (`GWithPointSize(SuperGSize::k24pt)`) on consumer
  sign-in snackbars or the `24pt` tinted enterprise icon (`SymbolEnterprise`,
  `kTextSecondaryColor`) on managed accounts, centered inside the `32pt × 32pt`
  trailing slot.
- **No icons inside the action button**: Keep the trailing action button
  text-only (`1`–`2` short words in Semibold Subheadline) to maintain a compact
  footprint alongside the message text.
