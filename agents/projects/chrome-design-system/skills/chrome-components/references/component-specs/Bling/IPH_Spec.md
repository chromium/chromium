# IPH Spec (Bling)

This document maps the specifications of the **IPH (In-Product Help)** (Bling)
component across Figma and code.

______________________________________________________________________

## Overview

The **IPH (In-Product Help)** bubble is a transient, anchored speech-bubble
callout that surfaces brief instructional or informative messages to introduce
or guide users through Chrome features, modeled in Figma in Simple (single-text
with optional close icon) and Compound (title, body, and optional bottom action
button) variants across eight tail positions. On iOS (Bling), Chrome implements
this custom UIKit component with `BubbleView` and `BubbleViewController`
orchestrated by `BubbleViewControllerPresenter` (with specialized guided-tour
and gesture-IPH extensions), supporting timed auto-dismissal, tap/swipe
dismissal, Dynamic Type scaling, and VoiceOver announcements.

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                        |
| :----------------- | :--------------------------------------------------------------------------------------------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `IPH`                                                                                                                                          | `BubbleViewController`<br>`BubbleView`<br>`BubbleViewControllerPresenter`                                                                                                                                                                                                                                                                                                                                          |
| **Source Files**   | [Figma Link: `IPH` (`2107:11179`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2107-11179&m=dev) | [ios/chrome/browser/bubble/ui_bundled/bubble_view_controller.h](//src/ios/chrome/browser/bubble/ui_bundled/bubble_view_controller.h)<br>[ios/chrome/browser/bubble/ui_bundled/bubble_view.h](//src/ios/chrome/browser/bubble/ui_bundled/bubble_view.h)<br>[ios/chrome/browser/bubble/ui_bundled/bubble_view_controller_presenter.h](//src/ios/chrome/browser/bubble/ui_bundled/bubble_view_controller_presenter.h) |

> Source page:
> [IPH (`2128:6141`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2128-6141)
> (contains showcase frame `Core-components/IPH` `2128:9698` and `Guidance/IPH`
> `2156:13035`). The main component set lives in the Admin Core container
> [IPH (`4095:14473`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=4095-14473&m=dev).
>
> Related Bling implementations, helpers & specialized presenters:
> [bubble_view.mm](//src/ios/chrome/browser/bubble/ui_bundled/bubble_view.mm),
> [bubble_view_controller.mm](//src/ios/chrome/browser/bubble/ui_bundled/bubble_view_controller.mm),
> [bubble_view_controller_presenter.mm](//src/ios/chrome/browser/bubble/ui_bundled/bubble_view_controller_presenter.mm),
> [bubble_constants.h](//src/ios/chrome/browser/bubble/ui_bundled/bubble_constants.h),
> [bubble_constants.mm](//src/ios/chrome/browser/bubble/ui_bundled/bubble_constants.mm),
> [bubble_util.h](//src/ios/chrome/browser/bubble/ui_bundled/bubble_util.h),
> [bubble_util.mm](//src/ios/chrome/browser/bubble/ui_bundled/bubble_util.mm),
> [bubble_presenter.h](//src/ios/chrome/browser/bubble/ui_bundled/bubble_presenter.h),
> [guided_tour_bubble_view_controller_presenter.h](//src/ios/chrome/browser/bubble/ui_bundled/guided_tour/guided_tour_bubble_view_controller_presenter.h),
> [guided_tour_bubble_view_controller_presentation_controller.mm](//src/ios/chrome/browser/bubble/ui_bundled/guided_tour/guided_tour_bubble_view_controller_presentation_controller.mm),
> [gesture_in_product_help_view.h](//src/ios/chrome/browser/bubble/ui_bundled/gesture_iph/gesture_in_product_help_view.h),
> and
> [toolbar_swipe_gesture_in_product_help_view.h](//src/ios/chrome/browser/bubble/ui_bundled/gesture_iph/toolbar_swipe_gesture_in_product_help_view.h).

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes:

- **`IPH`** (`2107:11179`, component set — 16 variants): `Position` (`Top` |
  `Top Right` | `Top Left` | `Bottom` | `Bottom Right` | `Bottom Left` | `Left`
  | `Right`) × `Variant` (`Simple` | `Compound`), plus variant-scoped boolean
  properties `Close` (`false` | `true`, default `false` on `Variant=Simple`) and
  `Button` (`false` | `true`, default `false` on `Variant=Compound`).

| Feature / Variant                                 | Figma Component                                                                  | Bling (iOS)                                                                                                                                                                                                                            |
| :------------------------------------------------ | :------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Simple (text only)**                            | `Variant=Simple`, `Close=false`                                                  | `BubbleViewTypeDefault` (`showsCloseButton:NO`, `title:nil`, `showsNextButton:NO`, `textAlignment:NSTextAlignmentCenter`)                                                                                                              |
| **Simple with close button**                      | `Variant=Simple`, `Close=true`                                                   | `BubbleViewTypeWithClose` (`showsCloseButton:YES`, `title:nil`, `showsNextButton:NO`, `textAlignment:NSTextAlignmentNatural`, floating arrow enabled via `arrowIsFloating`)                                                            |
| **Compound (title + body)**                       | `Variant=Compound`, `Button=false`                                               | `BubbleViewTypeRich` (`showsCloseButton:NO`, non-empty `title`, `showsNextButton:NO`, `textAlignment:NSTextAlignmentNatural`)                                                                                                          |
| **Compound with action button**                   | `Variant=Compound`, `Button=true` (shows separator + trailing `"Next"` button)   | `BubbleViewTypeRichWithNext` (`showsCloseButton:NO`, non-empty `title`, `showsNextButton:YES`, `textAlignment:NSTextAlignmentNatural`; button defaults to `"Next"` or `"Got it"` on the last page, or accepts `customNextButtonTitle`) |
| **Bubble above target, centered tail**            | `Position=Top` (tail on bottom center pointing down)                             | `BubbleArrowDirectionDown` + `BubbleAlignmentCenter`                                                                                                                                                                                   |
| **Bubble above & right of target (leading tail)** | `Position=Top Right` (tail on bottom-left pointing down)                         | `BubbleArrowDirectionDown` + `BubbleAlignmentTopOrLeading` (mirrored in RTL)                                                                                                                                                           |
| **Bubble above & left of target (trailing tail)** | `Position=Top Left` (tail on bottom-right pointing down)                         | `BubbleArrowDirectionDown` + `BubbleAlignmentBottomOrTrailing` (mirrored in RTL)                                                                                                                                                       |
| **Bubble below target, centered tail**            | `Position=Bottom` (tail on top center pointing up)                               | `BubbleArrowDirectionUp` + `BubbleAlignmentCenter`                                                                                                                                                                                     |
| **Bubble below & right of target (leading tail)** | `Position=Bottom Right` (tail on top-left pointing up)                           | `BubbleArrowDirectionUp` + `BubbleAlignmentTopOrLeading` (mirrored in RTL)                                                                                                                                                             |
| **Bubble below & left of target (trailing tail)** | `Position=Bottom Left` (tail on top-right pointing up)                           | `BubbleArrowDirectionUp` + `BubbleAlignmentBottomOrTrailing` (mirrored in RTL)                                                                                                                                                         |
| **Bubble left of target, centered tail**          | `Position=Left` (tail on right center pointing right)                            | `BubbleArrowDirectionTrailing` + `BubbleAlignmentCenter` (in LTR; mirrors to leading/trailing in RTL)                                                                                                                                  |
| **Bubble right of target, centered tail**         | `Position=Right` (tail on left center pointing left)                             | `BubbleArrowDirectionLeading` + `BubbleAlignmentCenter` (in LTR; mirrors to leading/trailing in RTL)                                                                                                                                   |
| **Side-anchored top/bottom-aligned tail**         | *(Not modeled in Figma — `Left` and `Right` only center the tail vertically)*    | `BubbleArrowDirectionLeading` / `BubbleArrowDirectionTrailing` + `BubbleAlignmentTopOrLeading` or `BubbleAlignmentBottomOrTrailing`                                                                                                    |
| **Floating / arbitrary arrow offset**             | *(Not modeled in Figma — fixed `left-[12px]` / `right-[12px]` or centered)*      | `BubbleView.alignmentOffset` + `bubble_util::FloatingArrowAlignmentOffset(...)` (automatically active for `BubbleViewTypeWithClose`)                                                                                                   |
| **Multi-step page control dots**                  | *(Not modeled in Figma)*                                                         | `BubblePageControlPage` (`First`…`Fifth`) + `totalPageControlPages` (defaults to 4, capped at 5) rendered on the leading side of the footer row alongside `_nextButton` in `BubbleViewTypeRichWithNext`                                |
| **Guided-tour spotlight dimming backdrop**        | *(Not modeled in Figma)*                                                         | `GuidedTourBubbleViewControllerPresenter` + `GuidedTourBubbleViewControllerPresentationController` (`50%` black dimming overlay with rounded cutout over `_anchorView`)                                                                |
| **Animated gesture-coaching overlay**             | *(Not modeled in Figma)*                                                         | `GestureInProductHelpView` / `ToolbarSwipeGestureInProductHelpView` (composes `BubbleView` over a blurred backdrop with animated finger-swipe indicator and bottom dismiss pill)                                                       |
| **Hidden / emerging arrow state**                 | *(Not modeled in Figma)*                                                         | `[BubbleView setArrowHidden:animated:]` slides `_arrow` behind `_background` (`0pt` ↔ `kArrowHeight`)                                                                                                                                  |
| **Title + close button combination**              | *(Not modeled in Figma — `Close` only on `Simple`, `Button` only on `Compound`)* | Supported at the `BubbleView` designated initializer level (`showsCloseButton:YES` + `title:`), though not exposed as a `BubbleViewType` enum case in `BubbleViewController`                                                           |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

Values verified in `bubble_view.mm`, `bubble_util.mm`, `bubble_constants.mm`,
and `ios/chrome/common/ui/colors/resources/Assets.xcassets/` are marked ✓
(match) or ⚠ (mismatch).

| Design Attribute                                         | Figma Design Token                                                                                                                                                                   | Bling (iOS)                                                                                                                                                                                                                                  |
| :------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Container & Tail Background**                          | `bling/sys/action/secondary` (`#1a73e8` Light)                                                                                                                                       | `kBlueColor` (`blue_color.colorset`: Display P3 `#1A73E8` Light / `#8AB4F8` Dark) applied to `_background.backgroundColor` and `_arrowLayer.fillColor` ✓                                                                                     |
| **Foreground Text & Icons (Title, Body, Close, Action)** | `bling/macro/IPH/IPH-text` (`#ffffff` Light)                                                                                                                                         | `kSolidButtonTextColor` (`solid_button_text_color.colorset`: Display P3 `#FFFFFF` Light / `#202124` Dark) applied to `_label`, `_titleLabel`, `_closeButton.tintColor`, and `_nextButton` ✓                                                  |
| **Compound Action Separator Color**                      | `Separator` (`2223:4431`): `bling/sys/outline/separator-vibrant` (`#e6e6e6` Light)                                                                                                   | `kSeparatorColor` (`separator_color.colorset`: Display P3 `#E8EAEC` Light / `#474C50` Dark) ⚠                                                                                                                                                |
| **Compound Action Separator Height**                     | `0.5px`                                                                                                                                                                              | `AlignValueToLowerPixel(0.5)` (`0.5pt` on 2× displays, `0.33pt` on 3× displays) ⚠                                                                                                                                                            |
| **Page Control Dot Colors**                              | *(Not modeled in Figma)*                                                                                                                                                             | Active: `kSolidButtonTextColor` (100% alpha); Inactive: `[kSolidButtonTextColor colorWithAlphaComponent:0.45]`                                                                                                                               |
| **Simple Body Typography**                               | `Body/Medium (Regular)` — `SF Pro` Regular (`400`), `15px` (`bling/font/font-size/body/body-medium`), line height `20px`, tracking `-0.25px`                                         | `UIFontTextStyleSubheadline` (`15pt` Regular / `20pt` line height at default Dynamic Type Large; scales dynamically up to optional `maximumContentSizeCategory`) ✓                                                                           |
| **Compound Title Typography**                            | `Body/Large (Semibold)` — `SF Pro` Semibold (`590`), `17px` (`bling/font/font-size/body/body-large`), line height `22px`, tracking `-0.41px`                                         | `UIFontTextStyleHeadline` (`17pt` Semibold / `22pt` line height at default Dynamic Type Large) ✓                                                                                                                                             |
| **Compound Body Typography**                             | `Footnote/Footnote (Regular)` — `SF Pro` Regular (`400`), `13px` (`bling/font/font-size/footnote/footnote`), line height `18px`, tracking `-0.08px`                                  | `UIFontTextStyleFootnote` (`13pt` Regular / `18pt` line height at default Dynamic Type Large; switches automatically when `titleString.length > 0`) ✓                                                                                        |
| **Compound Action Button Typography**                    | `Body/Large (Semibold)` — `SF Pro` Semibold (`590`), `17px`, line height `22px`, tracking `-0.41px`                                                                                  | `UIFontTextStyleHeadline` (`17pt` Semibold / `22pt` line height at default Dynamic Type Large) ✓                                                                                                                                             |
| **Close Icon Symbol & Size**                             | SF Symbol `xmark` (`17px` `SF Pro Medium` weight `510` inside `16px × 16px` icon frame)                                                                                              | `SymbolWithPointSize(SymbolXMark, kSymbolBubblePointSize)` (`xmark`, `17pt`, `UIImageSymbolWeightMedium`, `UIImageSymbolScaleMedium`) ✓                                                                                                      |
| **Close Button Touch Target & Inset**                    | Hugs `16px × 16px` icon; vertically centered; `44px` gap (`bling/shape/spacing/44`) from text                                                                                        | `48pt × 48pt` (`kCloseButtonSize = 48.0f`) pinned to top-trailing corner of `_background`, with `15pt` (`kCloseButtonTopTrailingPadding`) top & trailing content insets ⚠                                                                    |
| **Next Button Minimum Touch Target**                     | Hugs text label (`pr-16`), no explicit min size                                                                                                                                      | Width `>= 48pt` (`kNextButtonMinimumSize = 48.0f`), height `>= 42pt` (hardcoded `42.0f`), trailing-aligned with `16pt` trailing padding ⚠                                                                                                    |
| **Corner Radius**                                        | `bling/shape/corner-radius/15` (`15px`)                                                                                                                                              | `kBubbleCornerRadius = 15.0f` (`15pt`) ✓                                                                                                                                                                                                     |
| **Maximum Width**                                        | `375px` (`max-w-[375px]` on container)                                                                                                                                               | `kBubbleMaxWidth = 375.0f` (`375pt` in `bubble_util.mm`, applied to `BubbleView` outer bounds including `16pt` horizontal margins on each side → `343pt` visible container width when margins hold) ⚠                                        |
| **Internal Container Padding**                           | `bling/shape/spacing/16` (`16px` all sides on Simple; `16px` top/bottom/left on Compound with `16px` right padding on `Content` & `Button` so `Separator` is flush right)            | `kBubbleVerticalPadding = 16.0f`, `kBubbleHorizontalPadding = 16.0f` (`16pt`), `kNextButtonVerticalMargin = 16.0f` bottom padding below Next label ✓                                                                                         |
| **Outer View Margins**                                   | `0px` (component bounds match container; tail protrudes `-9px`)                                                                                                                      | `kBubbleHorizontalMargin = 16.0f` (optional, `UILayoutPriorityDefaultHigh`), `kBubbleVerticalMargin = 4.0f` (outside arrow tip) ⚠                                                                                                            |
| **Title-to-Body Spacing (Compound)**                     | `bling/shape/spacing/1` (`1px`)                                                                                                                                                      | `kTitleBottomMargin = 3.0f` (`3pt`) ⚠                                                                                                                                                                                                        |
| **Body-to-Separator Spacing (Compound)**                 | `bling/shape/spacing/15` (`15px`)                                                                                                                                                    | `kNextButtonVerticalMargin = 16.0f` (`16pt`) ⚠                                                                                                                                                                                               |
| **Separator-to-Button Spacing (Compound)**               | `bling/shape/spacing/11` (`11px`)                                                                                                                                                    | `kNextButtonSeparatorVerticalSpacing = 12.0f` (`12pt`) ⚠                                                                                                                                                                                     |
| **Tail / Arrow Dimensions**                              | `34px` base × `10px` asset (`9px` visible projection outside container, `1px` overlap)                                                                                               | `kArrowBase = 32pt` × `kArrowHeight = 9pt` visible projection (Bezier path adds `oscillationBuffer = 1pt` behind `_background`; cubic Bezier control points `0.243125` and `0.514375`) ⚠ (`34px` vs `32pt` base)                             |
| **Corner-Aligned Tail Center Offset**                    | `29px` from container edge (`left-[12px]` / `right-[12px]` + `17px` half-width; `28px` on `Position=Top Left` due to `right-[11px]`)                                                 | `BubbleDefaultAlignmentOffset() = 29pt` from `BubbleView` leading/trailing edge (or dynamic `FloatingArrowAlignmentOffset` for `BubbleViewTypeWithClose`) ✓ / ⚠                                                                              |
| **Drop Shadow / Elevation**                              | `Elevation/Elevation +12` (`bling/elevation/+3/Ambient/*`): color `bling/ref/color/iOS/black-8%` (`#00000014`, 8% black), offset `(0, 4px)`, blur `8px` (`radius 4px`), spread `3px` | `CALayer` shadow: `blackColor` at `kShadowOpacity = 0.1f` (10% black), `kShadowOffset = {0, 2}`, `kShadowRadius = 4.0f`, no spread ⚠                                                                                                         |
| **Page Control Dot Size & Spacing**                      | *(Not modeled in Figma)*                                                                                                                                                             | `SymbolCircleBadgeFill` (`circlebadge.fill`), `kPageControlPageSymbolPointSize = 8pt`, `8pt` inter-dot spacing, `>= 10pt` gap to `_nextButton`                                                                                               |
| **Animation & Visibility Durations**                     | *(Not modeled in Figma)*                                                                                                                                                             | Show/dismiss fade & `8pt` sink-down: `kMaterialDuration3` (`0.35s`, `UIViewAnimationOptionCurveEaseOut`); default auto-dismiss `kBubbleVisibilityDuration = 5.0s` (`kDefaultLongDurationBubbleVisibility = 8.0s`), engagement window `30.0s` |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. Compound separator trailing-edge constraint bug in `BubbleView`

- **Figma**: In `Variant=Compound` with `Button=true`, `Separator` is inset
  `16px` from the leading edge of `Container` and terminates flush with the
  trailing edge of `Container` (`0px` trailing inset).
- **Bling (`bubble_view.mm`)**: `_separator` is added as a subview of `self`
  (not `_background`), with `_separator.leadingAnchor` pinned to
  `_label.leadingAnchor` (`16pt` inside `_background`) and
  `_separator.trailingAnchor` pinned to `self.trailingAnchor` instead of
  `_background.trailingAnchor`. Because `_background` is inset from `self` by
  `kBubbleHorizontalMargin` (`16pt`, plus `kArrowHeight = 9pt` when
  `BubbleArrowDirectionTrailing`), the separator extends beyond the blue bubble
  container's trailing edge.

### 2. Static Figma max-width vs. margin-inclusive Bling sizing

- **Figma**: `max-w-[375px]` is applied directly to the blue `Container`, and
  the component bounds carry no external margins.
- **Bling (`bubble_util.mm`, `bubble_view.mm`)**: `kBubbleMaxWidth = 375.0f`
  constrains `BubbleView`'s total frame, which also reserves
  `kBubbleHorizontalMargin = 16pt` on both leading and trailing edges (at
  `UILayoutPriorityDefaultHigh`) and `kBubbleVerticalMargin = 4pt` above/below
  the arrow. As a result, a full-width Bling bubble renders with a `343pt`
  visible blue container unless pushed against screen bounds where the optional
  horizontal margin breaks. Additionally, `bubble_constants.h` contains a stale
  comment stating that non-default `BubbleViewType` values use full screen
  width, whereas `BubbleView`'s `sizeThatFits:` sizes all types to their optimal
  text width clamped by `maxBubbleSize`.

### 3. Close button alignment, spacing, and touch-target architecture

- **Figma**: On `Variant=Simple` with `Close=true`, the `16px × 16px` `xmark`
  icon sits vertically centered (`items-center`) beside the text with a fixed
  `44px` horizontal gap (`bling/shape/spacing/44`) and `16px` trailing container
  padding.
- **Bling (`bubble_view.mm`)**: `BubbleCloseButton()` creates a `48pt × 48pt`
  `UIButton` pinned to the **top-trailing** corner of `_background` (so on
  multi-line bubbles it stays top-aligned rather than vertically centered) with
  `15pt` top/trailing content insets and `0pt` extra spacing between
  `_label.trailingAnchor` and `_closeButton.leadingAnchor` (relying on the
  button's internal leading inset of `48 - 15 - glyphWidth ≈ 16pt`).
  Furthermore, `sizeThatFits:` reserves `MAX(48, 16) + 16 = 64pt` of total
  horizontal inset for close-button bubbles, creating asymmetric horizontal
  padding around the text.

### 4. Multi-step guided-tour and gesture-coaching capabilities missing from Figma

- **Figma**: Models only a standalone bubble with an optional single `"Next"`
  text button (`Button=true`) and no backdrop or step indicator.
- **Bling**:
  - `BubbleView` supports a horizontal dot `PageControl` (`1`–`5` dots,
    defaulting to `4`) on the leading edge of the Compound footer row alongside
    `"Next"` / `"Got it"` (or `customNextButtonTitle`).
  - `GuidedTourBubbleViewControllerPresenter` presents `BubbleViewController`
    modally over a `50%` black `dimmingView` with a rounded spotlight cutout
    (`CAShapeLayer` `kCAFillRuleEvenOdd`) around `_anchorView` that animates on
    rotation.
  - `GestureInProductHelpView` and `ToolbarSwipeGestureInProductHelpView` wrap a
    `BubbleView` inside a full-screen blurred coaching overlay (`6pt` blur
    radius) with a sliding finger-indicator ellipse and a bottom dismiss button.

### 5. Manual `CAShapeLayer` dark-mode arrow synchronization

- **Figma**: Container and tail fills share the same variable token
  (`bling/sys/action/secondary`) and switch automatically across variable modes.
- **Bling (`bubble_view.mm`)**: Because `_arrow` renders via a `CAShapeLayer`
  whose `fillColor` is a static `CGColorRef`, `BubbleView` must explicitly
  register for `UITraitUserInterfaceStyle`, `UITraitAccessibilityContrast`,
  `UITraitDisplayGamut`, `UITraitUserInterfaceIdiom`, and
  `UITraitUserInterfaceLevel` changes and update `_arrowLayer.fillColor` in
  `maybeChangeArrowColor:`.

### 6. `sizeThatFits:` over-counts vertical bottom padding when Next button is shown

- **Bling (`bubble_view.mm`)**: In `optimalTextSize:`, `showsNextButton` adds
  `kNextButtonVerticalMargin * 2 + kNextButtonSeparatorVerticalSpacing`
  (`16 * 2 + 12 = 44pt`) to `nextButtonTitleSize.height`, and then
  `sizeThatFits:` adds an additional `kNextButtonVerticalMargin` (`16pt`) plus
  the separator height (`0.5pt`) — reserving `16pt` more height than the Auto
  Layout constraints (`nextButtonConstraints`) require.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. Micro-spacing, geometry, and elevation drift

- **Title-to-body spacing (Compound)**: `1px` (`bling/shape/spacing/1`) in Figma
  vs. `3pt` (`kTitleBottomMargin`) in Bling.
- **Body-to-separator & separator-to-button spacing (Compound)**: `15px` /
  `11px` in Figma vs. `16pt` (`kNextButtonVerticalMargin`) / `12pt`
  (`kNextButtonSeparatorVerticalSpacing`) in Bling.
- **Arrow base width**: `34px` in Figma vs. `32pt` (`kArrowBase`) in Bling
  (visible projection height matches at `9px` / `9pt`).
- **Drop shadow**: Figma uses `Elevation/Elevation +12` (`8%` black, offset
  `(0, 4px)`, blur `8px`, spread `3px`), whereas Bling uses `10%` black, offset
  `(0, 2pt)`, radius `4pt`, with no spread.
- **Separator color & thickness**: Figma uses
  `bling/sys/outline/separator-vibrant` (`#e6e6e6`, `0.5px`), whereas Bling uses
  `kSeparatorColor` (`#E8EAEC` Light / `#474C50` Dark,
  `AlignValueToLowerPixel(0.5)` which renders `0.33pt` on 3× devices).
- **Next button minimum height**: Bling constrains `_nextButton.heightAnchor` to
  `>= 42pt`, which is `2pt` below Apple HIG's `44pt` minimum touch target.

### 2. Missing interactive states and behaviors in Figma

- **Pressed / highlighted states**: Neither the Simple `Close` button nor the
  Compound `Next` button (`UIButtonTypeSystem`) models a pressed/highlighted
  state in Figma.
- **Hidden arrow state**: `[BubbleView setArrowHidden:animated:]` (used during
  gesture-IPH transitions) is not modeled in Figma.
- **RTL & logical alignment**: Figma names corner positions physically
  (`Top Right`, `Top Left`, `Bottom Right`, `Bottom Left`, `Left`, `Right`),
  whereas Bling uses logical `BubbleArrowDirectionLeading` / `Trailing` and
  `BubbleAlignmentTopOrLeading` / `BottomOrTrailing` that mirror automatically
  in RTL locales via `base::i18n::IsRTL()` and `UseRTLLayout()`.

### 3. Figma component authoring inconsistencies

- **Asymmetric tail offset on `Position=Top Left`**: `Position=Top Right`,
  `Bottom Right`, and `Bottom Left` place the `34px`-wide tail `12px` from the
  container edge (`29px` center offset), whereas `Position=Top Left`
  (`2338:10938`) places it at `right-[11px]` (`28px` center offset).
- **Inconsistent `Position=Bottom Right` container cross-axis alignment**:
  `Position=Bottom Right, Variant=Simple` (`2338:10947`) uses `items-start` on
  `Container`, while all other Simple variants use `items-center`.
- **Single-line `whitespace-nowrap` in main variants**: Main `IPH` variants set
  single-line text without wrapping (`whitespace-nowrap`), whereas the showcase
  frame (`2128:9698`) overrides width to `328px` to demonstrate two-line
  wrapping.
- **Unused `Close` showcase**: Although `Variant=Simple` exposes a `Close`
  boolean property, none of the instances on the `Core-components/IPH` showcase
  frame (`2128:9698`) turn `Close=true` on.
- **Legacy snooze references in Bling code**: `bubble_constants.h` still defines
  `kBubbleViewSnoozeButtonIdentifier` and
  `IPHDismissalReasonType::kTappedSnooze`, and comments in `bubble_view.h`/`.mm`
  still mention a snooze button, even though the snooze button UI has been
  removed from `BubbleView`.

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- **Be instructional or informative**: Use In-Product Help to either explain how
  to find or use a feature (instructional) or clarify what a feature is and why
  it is useful (informative).
- **Keep copy brief and focused**: Aim for a single concise sentence. Avoid
  lengthy paragraphs, overly descriptive explanations, or promotional/marketing
  tone.
- **Treat IPH as transient**: An IPH bubble must never stay permanently on
  screen. Let simple tips dismiss automatically after a brief duration and
  always dismiss immediately when the user taps the target control, taps
  elsewhere, scrolls, or taps the close or action button.
- **Choose the right variant for complexity**:
  - Use the **Simple** variant for a short, single-thought tip pointing directly
    at a UI element; add the optional close button only when the user needs an
    explicit dismissal control.
  - Use the **Compound** variant when a distinct short title helps scannability
    above a supporting line of body text.
  - Add the bottom action button (and optional step dots) for multi-step guided
    tours or flows where the user must explicitly advance ("Next") or
    acknowledge ("Got it").
- **Anchor cleanly to the target element**: Position the bubble above, below, or
  beside the target control so the tail points directly at the referenced
  feature without obscuring the element itself or clipping off screen edges.
- **Avoid stacking or interrupting active tasks**: Show at most one IPH bubble
  at a time, and suppress presentation when modals, overlays, or competing
  banners are already visible.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **VoiceOver element model & custom actions**: `BubbleView` sets
  `isAccessibilityElement = YES`, exposes `titleLabel.text` as
  `accessibilityLabel` and `label.text` as `accessibilityValue`, and surfaces
  `_nextButton` and `_closeButton` via `accessibilityCustomActions` so VoiceOver
  users can trigger them directly without navigating inside the bubble. (Note:
  when `titleLabel` is `nil` on Simple bubbles, `accessibilityLabel` returns
  `nil` and VoiceOver relies on `accessibilityValue` plus
  `BubbleViewControllerPresenter.voiceOverAnnouncement`.)
- **VoiceOver & Switch Control dismissal behavior**:
  - Non-interactive bubbles (`BubbleViewTypeDefault`, `BubbleViewTypeRich`) post
    `UIAccessibilityAnnouncementNotification` after a `1.0s` delay
    (`kVoiceOverAnnouncementDelay`) so screen transitions do not cancel the
    speech, and auto-dismiss on timer.
  - Interactive bubbles (`BubbleViewTypeWithClose`,
    `BubbleViewTypeRichWithNext`) shift focus via
    `UIAccessibilityLayoutChangedNotification` and suppress auto-dismissal while
    `UIAccessibilityIsVoiceOverRunning()` or
    `UIAccessibilityIsSwitchControlRunning()` is active, keeping the bubble
    accessible until explicitly dismissed or until the keyboard hides
    (`UIKeyboardWillHideNotification`).
- **Dynamic Type & size clamping**: All text styles (`UIFontTextStyleHeadline`,
  `UIFontTextStyleSubheadline`, `UIFontTextStyleFootnote`) scale automatically
  on `UITraitPreferredContentSizeCategory` changes. Callers in constrained
  layouts can cap scaling via `maximumContentSizeCategory` rather than fixing
  font point sizes.
- **Touch targets**: `BubbleCloseButton` maintains a `48pt × 48pt` hit target
  regardless of the `17pt` glyph size; when customizing `_nextButton`, ensure
  comfortable vertical touch clearance (avoid shrinking below Apple HIG's `44pt`
  guideline; the current `42pt` minimum constraint should ideally be raised to
  `44pt`).
- **RTL & safe bounds**: Always check `canPresentInView:anchorPoint:` before
  presenting, and use logical `BubbleArrowDirectionLeading`/`Trailing` and
  `BubbleAlignmentTopOrLeading`/`BottomOrTrailing` values so bubble framing and
  arrow paths mirror cleanly in RTL languages.
- **Reduce Motion**: `GestureInProductHelpView` respects
  `UIAccessibilityIsReduceMotionEnabled()` for its coaching animation delays and
  motion; `BubbleViewController` fade/sink transitions (`0.35s`) should avoid
  aggressive motion.

### 3. Icon Usage Guidelines

- **Close icon (`xmark`)**: Rendered via
  `SymbolWithPointSize(SymbolXMark, kSymbolBubblePointSize)` (`17pt` Medium SF
  Symbol `xmark`), tinted with `kSolidButtonTextColor` for automatic Light/Dark
  contrast against `kBlueColor`, and paired with the localized
  `IDS_IOS_ICON_CLOSE` accessibility label.
- **Step indicator dots (`circlebadge.fill`)**: Multi-step Compound bubbles use
  `8pt` `SymbolCircleBadgeFill` icons tinted `kSolidButtonTextColor` (100%
  active, 45% inactive) with `8pt` spacing.
- **No arbitrary leading feature icons**: Unlike Desktop or Clank IPH bubbles,
  Bling's `BubbleView` and Figma `IPH` component do not include a leading
  feature icon or illustration slot; keep Bling IPH messages purely textual
  (plus the standard close or step indicators when applicable).
