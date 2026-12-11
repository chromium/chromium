# Message Spec (Bling)

This document maps the specifications of the **Message** (Bling) component
across Figma and code.

______________________________________________________________________

## Overview

The **Message** is an ephemeral, non-modal floating banner shown at contextual
moments to present a concise prompt with a single primary action and an optional
secondary options trigger that opens a detail modal. On iOS (Bling), Chrome
implements messages with `InfobarBannerViewController` (presented via
`InfobarBannerPresentationController` and `InfobarBannerOverlayCoordinator`),
supporting leading icons, favicons, or custom views, scrollable labels, swipe-up
dismissal, and a revamped pill-style layout that is enabled by default in
production.

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                  | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                    |
| :----------------- | :----------------------------------------------------------------------------------------------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Message`                                                                                                                                        | `InfobarBannerViewController`<br>`InfobarBannerPresentationController`                                                                                                                                                                                                                                                                                                         |
| **Source Files**   | [Figma Link: `Message` (`3896:1582`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=3896-1582&m=dev) | [ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_view_controller.h](//src/ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_view_controller.h)<br>[ios/chrome/browser/infobars/ui_bundled/presentation/infobar_banner_presentation_controller.h](//src/ios/chrome/browser/infobars/ui_bundled/presentation/infobar_banner_presentation_controller.h) |

> Source page:
> [`Message` (`3896:1859`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=3896-1859)
> — documentation canvas containing the showcase frame `Core-components/Message`
> (`3896:2950`) and UX guidance frame `Guidance/Message` (`3896:3223`). The main
> `Message` component (`3896:1582`) lives in Admin Core container
> [`Message` (`4093:20959`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=4093-20959&m=dev).
>
> Supporting Bling files:
> [infobar_banner_view_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_view_controller.mm),
> [infobar_banner_constants.h](//src/ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_constants.h)
> /
> [infobar_banner_constants.mm](//src/ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_constants.mm),
> [infobar_banner_consumer.h](//src/ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_consumer.h),
> [infobar_banner_delegate.h](//src/ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_delegate.h),
> [infobar_banner_interaction_delegate.h](//src/ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_interaction_delegate.h),
> [infobar_banner_presentation_state.h](//src/ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_presentation_state.h),
> [infobar_banner_accessibility_util.mm](//src/ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_accessibility_util.mm),
> [infobar_banner_animator.mm](//src/ios/chrome/browser/infobars/ui_bundled/presentation/infobar_banner_animator.mm),
> [infobar_banner_transition_driver.mm](//src/ios/chrome/browser/infobars/ui_bundled/presentation/infobar_banner_transition_driver.mm),
> [infobar_expand_banner_animator.mm](//src/ios/chrome/browser/infobars/ui_bundled/presentation/infobar_expand_banner_animator.mm),
> [infobar_constants.h](//src/ios/chrome/browser/infobars/ui_bundled/infobar_constants.h),
> [infobar_banner_overlay_coordinator.mm](//src/ios/chrome/browser/overlays/ui_bundled/infobar_banner/infobar_banner_overlay_coordinator.mm),
> [infobar_banner_overlay_mediator.mm](//src/ios/chrome/browser/overlays/ui_bundled/infobar_banner/infobar_banner_overlay_mediator.mm),
> and [features.mm](//src/ios/chrome/browser/shared/public/features/features.mm)
> (`kInfobarBannerRevamp`, enabled by default).

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes:

- **`Message`** (`3896:1582`, standalone `COMPONENT`, not a `COMPONENT_SET`): no
  variant axes; configured through component properties `label` (text, default
  `"Download File?"`), `body` (text, default `"Photoalbum.zip "`), `showBody`
  (boolean, default `true`), `showGear` (boolean, default `true`), and
  `swapIcon` (instance swap, default `arrow.down.to.line.circle`). The showcase
  frame `Core-components/Message` (`3896:2950`) displays three configured
  instances: `Badge+Gear+Detail` (`3896:2976`: `showBody=true, showGear=true`),
  `Badge+Gear` (`3896:2993`: `showBody=false, showGear=true`), and
  `Without Gear` (`3896:3013`: `showBody=false, showGear=false`).

| Feature / Variant                           | Figma Component                                                                  | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                            |
| :------------------------------------------ | :------------------------------------------------------------------------------- | :--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Title + Subtitle + Gear + Action**        | `Message` (`showBody=true`, `showGear=true`) — showcase `Badge+Gear+Detail`      | `InfobarBannerViewController` with non-empty `titleText`, `subtitleText`, `buttonText`, `presentsModal = YES`, and leading `iconImage` (default configuration across Save Password, Save Card, Translate, and Autofill infobars).                                                                                                                                                                                                                                                                                      |
| **Title + Gear + Action (No Subtitle)**     | `Message` (`showBody=false`, `showGear=true`) — showcase `Badge+Gear`            | `subtitleText = nil` or `""` hides `subTitleLabel` (`subTitleLabel.hidden = !self.subtitleText.length`) while keeping `openModalButton` visible (`presentsModal = YES`).                                                                                                                                                                                                                                                                                                                                               |
| **Title + Action (Without Gear)**           | `Message` (`showBody=false`, `showGear=false`) — showcase `Without Gear`         | `presentsModal = NO` hides `openModalButton` (`modalButton.hidden = YES`) and omits the modal custom accessibility action. Works with or without `subtitleText`.                                                                                                                                                                                                                                                                                                                                                       |
| **Revamped Pill Style vs. Legacy Style**    | *(Only legacy card layout is modeled)*                                           | Controlled by `IsInfobarBannerRevampEnabled()` (`kInfobarBannerRevamp` is `FEATURE_ENABLED_BY_DEFAULT` in [features.mm](//src/ios/chrome/browser/shared/public/features/features.mm)). Revamped mode (`setupRevampedBanner`) renders a pill/capsule container, filled Chrome Blue capsule CTA without a separator, Semibold `Headline` title, and circular icon container; legacy mode (`setupLegacyBanner`) matches Figma's rectangular-rounded card with vertical separator and text-only CTA.                       |
| **Leading Icon Badge (Tinted / Untinted)**  | `swapIcon` (always shown inside `30×30px` blue-tinted square)                    | `iconImage` with `useIconBackgroundTint = YES` (default) wraps the icon in a tinted container (`kBlueHaloColor` or custom `iconBackgroundColor`, e.g., `kRed500Color` in [sync_error_infobar_banner_overlay_mediator.mm](//src/ios/chrome/browser/overlays/ui_bundled/infobar_banner/sync_error/sync_error_infobar_banner_overlay_mediator.mm)). Setting `useIconBackgroundTint = NO` renders the icon without a background container; `ignoreIconColorWithTint = NO` preserves multicolor symbols (legacy path only). |
| **Leading Favicon / Custom View / No Icon** | *(Not modeled — badge slot cannot be hidden or swapped for favicon/custom view)* | `InfobarBannerConsumer` supports mutually exclusive `faviconImage` (elevated `36×36pt` card), `customView` (e.g., avatar view in [collaboration_group_infobar_banner_overlay_mediator.mm](//src/ios/chrome/browser/overlays/ui_bundled/infobar_banner/collaboration_group/collaboration_group_infobar_banner_overlay_mediator.mm)), `iconImage`, or none (`nil` omits the leading slot).                                                                                                                               |
| **Multi-Line Labels & Line Break Modes**    | *(Single-line samples; no line-limit properties)*                                | `titleNumberOfLines` and `subtitleNumberOfLines` default to `0` (unlimited wrapping, e.g., [save_address_profile_infobar_banner_overlay_mediator.mm](//src/ios/chrome/browser/overlays/ui_bundled/infobar_banner/autofill_address_profile/save_address_profile_infobar_banner_overlay_mediator.mm) sets `subtitleNumberOfLines = 1`); `subtitleLineBreakMode` defaults to `NSLineBreakByTruncatingTail`. Overflowing labels scroll inside `labelsScrollView`.                                                          |
| **Presentation & Interactive States**       | *(Not modeled — resting state only)*                                             | `InfobarBannerPresentationState` (`NotPresented`, `IsAnimating`, `Presented`); spring slide-in/out (`InfobarBannerAnimator`), long-press (`400ms`) and drag scale-up (`1.02×`) with elevated shadow, swipe-up dismissal (`-15pt` threshold) or snap-back, tap-to-modal press scale (`0.98×`) + expand (`InfobarExpandBannerAnimator`), and auto-dismiss timer (`8s` default / `15s` high-priority; suppressed under VoiceOver).                                                                                        |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

| Design Attribute                     | Figma Design Token (`Message`, `3896:1582`)                                                                                                                                                      | Bling (iOS) — Revamped Default (`kInfobarBannerRevamp` On) & Legacy (`kInfobarBannerRevamp` Off)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                   |
| :----------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Container Background**             | `bling/sys/background/grouped/secondary`<br>(`#FFFFFF`)                                                                                                                                          | **Both**: `kBackgroundColor` ([background_color.colorset](//src/ios/chrome/common/ui/colors/resources/Assets.xcassets/background_color.colorset/Contents.json): `#FFFFFF` light / `#353739` dark, Display P3 — identical values to `kGroupedSecondaryBackgroundColor`).                                                                                                                                                                                                                                                                                                                                                                                                                                                            |
| **Container Corner Radius**          | `bling/shape/corner-radius/13`<br>(`13px`)                                                                                                                                                       | **Revamped (default)**: Dynamic in `viewDidLayoutSubviews` — full pill (`bannerHeight / 2.0`) when `bannerHeight <= 90pt` (`kHeightCornerRadiusThreshold`), or `kInfobarBannerRevampCornerRadius` (`26pt`) when `bannerHeight > 90pt`.<br>**Legacy**: `kBannerViewCornerRadius` (`13pt`).                                                                                                                                                                                                                                                                                                                                                                                                                                          |
| **Container Elevation / Shadow**     | `Elevation/Elevation +13`:<br>offset `(0, 4)`, blur `12px`, spread `0`, color `bling/elevation/+13/Key/Color` (`#1F1F1F1F`)                                                                      | **Revamped (default)**: `offset (0, 4)` (`kInfobarBannerRevampContainerShadowYOffset`), `shadowRadius = 12pt`, `shadowOpacity = 0.25`, `shadowColor = [UIColor blackColor]`. Elevated (press/drag): Y offset `9pt`.<br>**Legacy**: `offset (0, 3)`, `shadowRadius = 9pt`, `shadowOpacity = 0.23`, `shadowColor = kToolbarShadowColor` (`#000000` at `20%` light / `90%` dark). Elevated: Y offset `8pt`.                                                                                                                                                                                                                                                                                                                           |
| **Container Width & Max Height**     | `356×70px` fixed sample frame                                                                                                                                                                    | **Both** (`InfobarBannerPresentationController`): Width = `min(398pt, windowWidth - 16pt)` (`kContainerMaxWidth = 398pt`, `kContainerHorizontalPadding = 8pt` per side), centered horizontally; height auto-fits content up to `kInfobarBannerMaxHeight = 230pt`.<br>**Revamped (default)**: Min height `72pt` (`44pt + 2×14pt`); labels stack min height `60pt` (`44pt + 2×8pt`).                                                                                                                                                                                                                                                                                                                                                 |
| **Container Edge Padding**           | Leading: `14px` (`bling/shape/spacing/14` on `Badge`)<br>Trailing: `0px` (action button carries `24px` inner padding)<br>Vertical: `15px` on `String`, `20px` on `Badge`, `8px` on `Gear+action` | **Revamped (default)**: Leading `8pt` (`kInfobarBannerRevampHorizontalEdgePadding`), trailing `12pt` (`kRevampContainerTrailingPadding`), label vertical margins `14pt` (`kInfobarBannerRevampVerticalPadding`).<br>**Legacy**: Leading & trailing `15pt` (`kContainerStackHorizontalPadding`), label vertical margins `18pt` (`kContainerStackVerticalPadding`).                                                                                                                                                                                                                                                                                                                                                                  |
| **Internal Horizontal Gaps**         | Icon→Text: `14px` (`Badge` trailing padding)<br>Text→Gear: `8px` (`bling/shape/spacing/8`) + `8px` gear leading padding (`16px` visual)<br>Gear→Separator: `8px` + `8px` (`16px` visual)         | **Revamped (default)**: Icon→Labels `12pt` (`kInfobarBannerRevampSpacingAfterIcon`), Labels→Gear `12pt` (`kRevampContainerStackSpacing`), Gear→Button `14pt` (midpoint of `kInfobarBannerRevampGearButtonMinSafeGap = 12pt` and `MaxSafeGap = 16pt`).<br>**Legacy**: Icon→Labels `14pt` (`kCustomSpacingAfterIcon`), `10pt` (`kContainerStackSpacing`) between labels, gear, separator, and button.                                                                                                                                                                                                                                                                                                                                |
| **Title-to-Subtitle Spacing**        | `0px` (stacked directly inside `String`)                                                                                                                                                         | **Revamped (default)**: `kRevampLabelsStackViewVerticalSpacing` (`3pt`).<br>**Legacy**: `kLabelsStackViewVerticalSpacing` (`2pt`).                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 |
| **Leading Icon Container**           | `30×30px` square, corner radius `bling/shape/corner-radius/5` (`5px`), padding `bling/shape/spacing/3` (`3px`), fill `bling/macro/message/message-icon-bg` (`#E8F0FE`)                           | **Revamped (default)**: `36×36pt` circle (`kRevampIconContainerSize = 36pt`, `cornerRadius = 18pt`) when `useIconBackgroundTint = YES`, fill `kBlueHaloColor` (`#E8F0FE` light / `#8AB4F9` at `24%` dark) or `iconBackgroundColor`; `24×24pt` transparent container when `useIconBackgroundTint = NO`.<br>**Legacy**: `28×28pt` square (`kInfobarBannerIconSize`), `kIconCornerRadius = 5pt`, fill `kBlueHaloColor` or `iconBackgroundColor`.<br>**Favicon (both)**: `36×36pt` (`kFaviconContainerSize`), `7pt` radius, `kBackgroundColor`, black shadow (`offset (0, 1)`, `radius 3pt`, `opacity 0.2`), `24×24pt` favicon (`5pt` radius).                                                                                         |
| **Leading Icon Glyph & Tint**        | `24×24px` SF Symbol (`Symbols/Small (Medium)`: `19px` / `22px`, SF Pro Medium `510`), tint `bling/sys/background/iOS-system/blue-3` (`#0077F7`)                                                  | **Revamped (default)**: `24×24pt` (`kInfobarBannerRevampIconSize`) `UIImageView` (`ScaleAspectFit`); callers typically supply `kInfobarSymbolPointSize = 18pt` symbols.<br>**Legacy**: `28pt` width (`kInfobarBannerIconSize`), `ScaleAspectFit`.<br>**Tint (both)**: `iconImageTintColor` if set, otherwise inherits `UIWindow.tintColor` → `kBlueColor` (`#1A73E8` light / `#8AB4F8` dark, set in [appearance_customization.mm](//src/ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm)).                                                                                                                                                                                                                    |
| **Title Typography & Color**         | `Body/Large (Regular)`: `SF Pro` Regular (`400`), `17px` / `22px`, `-0.43px` tracking; `bling/sys/text/primary` (`#000000`)                                                                      | **Revamped (default)**: `UIFontTextStyleHeadline` (`17pt` **Semibold** / `22pt` line height at default Dynamic Type, capped at `UIContentSizeCategoryAccessibilityMedium`), `kTextPrimaryColor` (`#000000` light / `#FFFFFF` dark).<br>**Legacy**: `UIFontTextStyleBody` (`17pt` Regular / `22pt` line height, uncapped), `kTextPrimaryColor`.                                                                                                                                                                                                                                                                                                                                                                                     |
| **Subtitle Typography & Color**      | `Footnote/Footnote (Regular)`: `SF Pro` Regular (`400`), `13px` / `18px`, `-0.08px` tracking; `bling/sys/text/secondary` (`#0D0D0FA8`)                                                           | **Both**: `UIFontTextStyleFootnote` (`13pt` Regular / `18pt` line height at default Dynamic Type; capped at `AccessibilityMedium` in revamped), `kTextSecondaryColor` (`#0D0D0F` at `66%` light / `#EBEBF5` at `60%` dark).                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                        |
| **Gear (Options) Icon & Hit Target** | `gearshape.fill`, `Symbols/Extra Small (Semibold)` (`14px` / `22px`, SF Pro Semibold `590`) in `24×24px` frame inside `40×54px` container; `bling/sys/action/level-5` (`#9AA0A6`)                | **Both**: `ExtendedTouchTargetButton` (`minimumDiameter = 44pt`; revamped also enforces `width >= 44pt`, `height == width`), `SymbolSettingsFilled` (`gearshape.fill`) at `kInfobarSymbolPointSize` (`18pt`), `tintColor = kTextSecondaryColor` (`#0D0D0F` at `66%` light / `#EBEBF5` at `60%` dark).                                                                                                                                                                                                                                                                                                                                                                                                                              |
| **Vertical Action Separator**        | `Separator` (`2223:4431`), `1px` width × `54px` height (`8px` top/bottom inset), `bling/sys/outline/separator-vibrant` (`#E6E6E6`)                                                               | **Revamped (default)**: **Removed** (no vertical separator).<br>**Legacy**: `1pt` (`kButtonSeparatorWidth`) × banner height minus `16pt` (`kButtonSeparatorPadding = 8pt` top/bottom), `kSeparatorColor` (`#E8EAEC` light / `#474C50` dark).                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       |
| **Primary Action Button**            | Text-only (`Action` width `88px`, `Button` padding `24px`); `Headline/Headline (Semibold)` (`17px` / `22px`, SF Pro Semibold `590`, `-0.4px` tracking); `bling/sys/action/secondary` (`#1A73E8`) | **Revamped (default)**: Filled capsule (`UIButtonConfiguration filledButtonConfiguration`, `CornerStyleCapsule`), fill `kBlueColor` (`#1A73E8` / `#8AB4F8`), text `kSolidButtonTextColor` (`#FFFFFF` / `#202124`), `15pt` SF Pro Semibold scaled via `UIFontTextStyleSubheadline` (capped at `ExtraExtraLarge`), `minimumScaleFactor = 0.8`, `numberOfLines = 2`, padding `10pt` V / `20pt` H, min height `44pt`, max width `40%` of banner, blue drop shadow (`offset (0, 2)`, `radius 4pt`, `opacity 0.25`, `kBlueColor`).<br>**Legacy**: `UIButtonTypeSystem` text-only button, fixed `75pt` width (`kButtonWidth`), full banner height, `UIFontTextStyleHeadline` (max `45pt`), inherits `kBlueColor` (`#1A73E8` / `#8AB4F8`). |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. Figma models the legacy card while Bling ships the revamped pill banner by default

- **Figma**: `Message` (`3896:1582`) reflects the pre-revamp card: `13px` corner
  radius, `30×30px` rounded-square icon badge, `Body/Large (Regular)` title,
  `1px` vertical separator, and a text-only primary action button.
- **Bling (iOS)**: `kInfobarBannerRevamp` is `FEATURE_ENABLED_BY_DEFAULT` in
  [features.mm](//src/ios/chrome/browser/shared/public/features/features.mm), so
  production Bling runs `setupRevampedBanner` in
  [infobar_banner_view_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_view_controller.mm).
  This diverges from Figma across nearly every visual token: dynamic full-pill
  (`height / 2`) or `26pt` container radius, `36×36pt` circular icon container,
  Semibold `UIFontTextStyleHeadline` title, removal of the vertical separator,
  and a filled Chrome Blue capsule CTA (`15pt` Semibold `kSolidButtonTextColor`
  text with a colored blue drop shadow). The legacy code path remains only
  behind disabling `kInfobarBannerRevamp`.

### 2. Leading icon tint mismatch and revamped `ignoreIconColorWithTint` regression

- **Figma**: Tints the leading icon with iOS System Blue
  (`bling/sys/background/iOS-system/blue-3`, `#0077F7`) over `#E8F0FE`.
- **Bling (iOS)**: Inherits Chrome Blue (`kBlueColor`: `#1A73E8` light /
  `#8AB4F8` dark) from `UIWindow.tintColor` when `iconImageTintColor` is unset.
  Furthermore, `configureIconImageContainer` (legacy) forces
  `UIImageRenderingModeAlwaysTemplate` when
  `useIconBackgroundTint && ignoreIconColorWithTint`, whereas
  `configureRevampedIconImageContainer` ignores `ignoreIconColorWithTint`
  altogether — meaning template conversion depends on how each mediator
  constructs the `UIImage`. In addition, `configureCustomViewContainer` still
  constrains `_customView.widthAnchor` to legacy `kInfobarBannerIconSize`
  (`28pt`) even when revamped mode is active.

### 3. Post-load consumer setters do not refresh icon views or accessibility state

- **Bling (iOS)**: In
  [infobar_banner_view_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_view_controller.mm),
  `setIconImageTintColor:`, `setUseIconBackgroundTint:`,
  `setIgnoreIconColorWithTint:`, and `setIconBackgroundColor:` (as well as
  `iconImage`, `faviconImage`, `customView`, `titleNumberOfLines`,
  `subtitleNumberOfLines`, `subtitleLineBreakMode`, and
  `bannerAccessibilityLabel`) are only consumed during `viewDidLoad`; mutating
  them after the view loads has no visual effect. Likewise, `setTitleText:` and
  `setSubtitleText:` update the visible `UILabel`s without refreshing
  `labelsStackView.accessibilityLabel`, and `setButtonText:` does not rebuild
  `self.view.accessibilityCustomActions`.

### 4. Responsive sizing, scrollable overflow, and Dynamic Type caps vs. fixed Figma frame

- **Figma**: Defines a static `356×70px` frame with no responsive width bounds,
  height limit, or Dynamic Type scaling behavior.
- **Bling (iOS)**:
  [infobar_banner_presentation_controller.mm](//src/ios/chrome/browser/infobars/ui_bundled/presentation/infobar_banner_presentation_controller.mm)
  sizes width to `min(398pt, windowWidth - 16pt)` and caps height at
  `kInfobarBannerMaxHeight` (`230pt`). When text grows under Dynamic Type or
  long copy, `labelsScrollView` allows vertical scrolling (cooperating with
  swipe-up dismissal in `gestureRecognizerShouldBegin:` so dragging up scrolls
  to the bottom before dismissing). In revamped mode, Bling additionally caps
  the banner's `maximumContentSizeCategory` at
  `UIContentSizeCategoryAccessibilityMedium` and the action button at
  `UIContentSizeCategoryExtraExtraLarge` (with a `40%` width ceiling and `0.8`
  `minimumScaleFactor`).

### 5. Dual shadow implementation across legacy and revamped paths

- **Figma**: Applies `Elevation/Elevation +13` (`offset (0, 4)`, blur `12px`,
  `#1F1F1F1F`).
- **Bling (iOS)**: Legacy mode uses `kToolbarShadowColor` (`#000000` at `20%`
  light / `90%` dark) multiplied by `0.23` opacity (`offset (0, 3)`, radius
  `9pt`) and refreshes `view.layer.shadowColor` on trait changes. Revamped mode
  switches the container shadow to static `[UIColor blackColor]` at `0.25`
  opacity (`offset (0, 4)`, radius `12pt`) — closer to Figma's geometry, though
  stronger in alpha — and introduces a second colored shadow (`kBlueColor`,
  `offset (0, 2)`, radius `4pt`, `opacity 0.25`) on the filled capsule button.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. Unmodeled leading-slot modes (no icon, favicon card, custom view, semantic colors)

Figma's `Message` component always displays a `30×30px` blue-tinted icon badge
with no boolean toggle to hide it or switch container styles. Bling supports
five distinct leading presentations: a tinted icon badge (with optional semantic
overrides such as `kRed500Color` + `kPrimaryBackgroundColor` for sync errors), a
bare untinted icon (`useIconBackgroundTint = NO`), an elevated `36×36pt`
rounded-square favicon card (`faviconImage`, `7pt` corner radius with subtle
drop shadow), a caller-supplied `customView` (e.g., user avatar in tab group
collaboration notices), or no leading view at all.

### 2. Unmodeled motion, gesture, hover, and auto-dismissal states

Figma models only the static resting state. Bling implements interactive
lifecycle states (`InfobarBannerPresentationState`: `NotPresented`,
`IsAnimating`, `Presented`), spring slide-in/out transitions (`1.0s`, damping
`0.85` in
[infobar_banner_animator.mm](//src/ios/chrome/browser/infobars/ui_bundled/presentation/infobar_banner_animator.mm)),
long-press (`400ms`) and drag elevation (`1.02×` scale + elevated shadow Y
offset), swipe-up dismissal (`-15pt` threshold) with spring snap-back,
tap-to-modal press scale (`0.98×`, `50ms` in/out) followed by
`InfobarExpandBannerAnimator`, double-tap deduplication on the primary action,
iPadOS pointer hover effects (`UIPointerStyle`), and automatic timeout dismissal
(`8s` default / `15s` high-priority in
[infobar_constants.h](//src/ios/chrome/browser/infobars/ui_bundled/infobar_constants.h),
deferred until active touch gestures complete and disabled when VoiceOver is
running).

### 3. Gear icon color, point size, and touch-target mismatch

Figma renders `gearshape.fill` at `14px` Semibold in `bling/sys/action/level-5`
(`#9AA0A6`) inside a `40×54px` container. Bling renders `SymbolSettingsFilled`
(`gearshape.fill`) at `kInfobarSymbolPointSize` (`18pt`) tinted with
`kTextSecondaryColor` (`rgba(13, 13, 15, 0.66)` light /
`rgba(235, 235, 245, 0.60)` dark) inside an `ExtendedTouchTargetButton` that
guarantees a `44pt`-diameter circular hit region (and `44×44pt` layout bounds in
revamped mode).

### 4. Primary action button sizing, wrapping, and copy limits

Figma's `Guidance/Message` states *"Action should be limited to one word"* and
gives the text-only `Action` frame a fixed `88px` width (`1px` separator +
`24px`-padded button). Bling Legacy uses a `75pt` fixed width with multi-line
wrapping and `adjustsFontSizeToFitWidth`, while Bling Revamped replaces the
separator + text button with an auto-sized filled capsule button (`20pt`
horizontal / `10pt` vertical padding, `44pt` minimum height, up to 2 lines,
`0.8` `minimumScaleFactor`, capped at `40%` of banner width) to accommodate
longer localized strings without clipping.

### 5. Incomplete Figma guidance and showcase inconsistencies

In `Guidance/Message` (`3896:3223`), the `Do´s-Don´ts` frame (`3896:3237`) is
hidden with `"TBD"` placeholder copy, and the `Usage` illustration shows a
three-line subtitle (*"To Google Password Manager for maximilian@google.com"*)
with a multicolor icon and legacy separator layout. In `Core-components/Message`
(`3896:2950`), the three showcase instances mix title capitalization (*"Download
file?"* vs. *"Download File?"*) and the middle `Badge+Gear` instance
(`3896:2993`) uses a slightly different clipping/drop-shadow override than its
siblings.

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- **Contextual triggers only**: Present a message only in response to a clear
  user action or relevant page event (such as submitting a password, initiating
  a file download, or landing on a translatable page). Never serve messages
  unprompted without surrounding context.
- **Ephemeral and non-blocking**: Messages are transient banners that disappear
  automatically after a short delay and allow users to keep interacting with the
  page underneath or swipe upward to dismiss immediately. Use a modal dialog or
  bottom sheet instead when a decision is mandatory before proceeding.
- **Single primary action**: Keep every message focused on one clear primary
  action with concise copy — ideally a single strong verb (such as *Save*,
  *Translate*, or *Download*).
- **Optional secondary options**: Include the trailing settings icon only when
  the user can inspect or adjust additional details (such as editing credentials
  or choosing translation languages) in a follow-up options modal. Omit it when
  no secondary configuration exists.
- **Concise copy**: Limit the title to a short, scannable phrase and keep the
  optional detail line brief so the banner remains compact and readable at a
  glance without requiring users to scroll inside the banner.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **Non-modal overlay presentation & VoiceOver focus**: Always present
  `InfobarBannerViewController` through `InfobarBannerOverlayCoordinator` (and
  `InfobarBannerPresentationController`), which anchors the banner below the top
  omnibox (`kTopOmniboxGuide`) or `4pt` below the top toolbar when the bottom
  omnibox is active (`kInfobarTopPaddingBottomOmnibox`). On presentation
  completion, `UpdateBannerAccessibilityForPresentation` sets
  `accessibilityViewIsModal = NO` on the superview, prepends `banner_view` to
  `presenting_view_controller.accessibilityElements`, and posts
  `UIAccessibilityLayoutChangedNotification` so VoiceOver lands on the banner
  while still allowing users to navigate to the page behind it.
- **VoiceOver auto-dismissal suppression**: `InfobarBannerOverlayCoordinator`
  skips scheduling the auto-dismiss timer when
  `UIAccessibilityIsVoiceOverRunning()` is true, ensuring VoiceOver users have
  unlimited time to inspect and act on the message until they explicitly accept
  or dismiss it.
- **Labels & custom accessibility actions**: `labelsStackView` aggregates title
  and subtitle into a single accessible element (`"%@,%@"` by default, or
  overridden via `bannerAccessibilityLabel`). The banner root view exposes
  `UIAccessibilityCustomAction` entries for accepting (`buttonText`), dismissing
  (`IDS_IOS_INFOBAR_BANNER_DISMISS_HINT`, *"Dismiss"*), and opening options
  (`IDS_IOS_INFOBAR_BANNER_OPTIONS_HINT`, *"More options"*, when
  `presentsModal = YES`). Configure all consumer properties before presentation
  so labels and custom actions stay synchronized.
- **Touch targets, Dynamic Type & scrolling**: Both the primary action button
  (`height >= 44pt` in revamped mode) and `openModalButton`
  (`ExtendedTouchTargetButton`, `minimumDiameter = 44pt`) satisfy Apple HIG's
  `44×44pt` minimum touch target. Labels use Dynamic Type
  (`adjustsFontForContentSizeCategory = YES`) inside `labelsScrollView` up to
  `kInfobarBannerMaxHeight` (`230pt`), with revamped content size caps
  (`AccessibilityMedium` on the banner, `ExtraExtraLarge` on the primary button)
  to prevent button overflow.
- **iPadOS Pointer & RTL support**: Both `infobarButton` and `openModalButton`
  enable `pointerInteractionEnabled = YES` with shape-matched
  `pointerStyleProvider` (capsule/rounded-rect for the primary CTA, circle for
  the gear button). Horizontal `UIStackView` layout and
  `NSDirectionalEdgeInsets` mirror automatically for right-to-left (RTL)
  locales.

### 3. Icon Usage Guidelines

- **Standard leading icon**: Supply an SF Symbol or vector icon at
  `kInfobarSymbolPointSize` (`18pt`) via `setIconImage:`. Keep
  `useIconBackgroundTint = YES` (default) so the icon sits inside the circular
  (revamped) or rounded-square (legacy) `kBlueHaloColor` container with
  `kBlueColor` foreground tinting.
- **Multicolor & semantic icons**: For branded multicolor assets (such as Google
  Password Manager's key glyph), supply a `UIImageRenderingModeAlwaysOriginal`
  image and set `ignoreIconColorWithTint = NO` (or `useIconBackgroundTint = NO`
  when no halo container is desired). For high-severity error banners (such as
  sync errors), override `iconBackgroundColor` (`kRed500Color`) and
  `iconImageTintColor` (`kPrimaryBackgroundColor`).
- **Mutual exclusivity of leading slots**: Configure at most one of
  `faviconImage`, `iconImage`, or `customView` per banner;
  `InfobarBannerViewController` enforces mutual exclusivity with `DCHECK`s.
- **Trailing options icon**: Never substitute custom icons for the secondary
  options button; `InfobarBannerViewController` standardizes on
  `SymbolSettingsFilled` (`gearshape.fill`) tinted with `kTextSecondaryColor`
  and toggled solely via `presentsModal`.
