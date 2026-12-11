# Spinner Progress Spec (Bling)

This document maps the specifications of the **Spinner Progress**
(`Progress-indicator` in Bling Figma) component across Figma and code.

______________________________________________________________________

## Overview

The **Spinner Progress** is an indeterminate circular activity indicator that
informs users an operation or content load is underway without implying a
specific duration, offered in two sizes with an optional accompanying status
label. On iOS (Bling), Chrome renders indeterminate spinners with Apple's native
UIKit `UIActivityIndicatorView` (directly or via shared helpers, table cell
configurations, button configurations, and modal overlays), supplemented by
`GradientActivityIndicatorView` for AI surfaces and separate determinate bars
such as `ToolbarProgressBar` for page loading.

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                               | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                            |
| :----------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------ | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Progress-indicator`                                                                                                                                          | `UIActivityIndicatorView`<br>`ActivityIndicatorContentConfiguration`<br>`ActivityIndicatorCellContentView`<br>`ActivityOverlayView`<br>`ActivityOverlayViewController`<br>`ActivityOverlayCoordinator`<br>`TableViewLoadingView`<br>`TableViewActivityIndicatorHeaderFooterItem`<br>`TableViewActivityIndicatorHeaderFooterView`<br>`BarButtonActivityIndicator`<br>`SpinningOverlayView`<br>`HomeWaitingView`<br>`GradientActivityIndicatorView`                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                      |
| **Source Files**   | [Figma Link: `Progress-indicator` (`3356:22133`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=3356-22133&m=dev) | UIKit (`UIActivityIndicatorView`) — [Apple UIKit UIActivityIndicatorView](https://developer.apple.com/documentation/uikit/uiactivityindicatorview)<br>[ios/chrome/browser/shared/ui/util/uikit_ui_util.h](//src/ios/chrome/browser/shared/ui/util/uikit_ui_util.h)<br>[ios/chrome/browser/shared/ui/table_view/content_configuration/activity_indicator_content_configuration.h](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/activity_indicator_content_configuration.h)<br>[ios/chrome/browser/shared/ui/table_view/content_configuration/activity_indicator_content_view.h](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/activity_indicator_content_view.h)<br>[ios/chrome/browser/shared/ui/elements/activity_overlay_view.h](//src/ios/chrome/browser/shared/ui/elements/activity_overlay_view.h)<br>[ios/chrome/browser/shared/ui/elements/activity_overlay_view_controller.h](//src/ios/chrome/browser/shared/ui/elements/activity_overlay_view_controller.h)<br>[ios/chrome/browser/shared/ui/elements/activity_overlay_coordinator.h](//src/ios/chrome/browser/shared/ui/elements/activity_overlay_coordinator.h)<br>[ios/chrome/browser/shared/ui/table_view/table_view_loading_view.h](//src/ios/chrome/browser/shared/ui/table_view/table_view_loading_view.h)<br>[ios/chrome/browser/shared/ui/table_view/cells/table_view_activity_indicator_header_footer_item.h](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_activity_indicator_header_footer_item.h)<br>[ios/chrome/browser/settings/ui_bundled/bar_button_activity_indicator.h](//src/ios/chrome/browser/settings/ui_bundled/bar_button_activity_indicator.h)<br>[ios/chrome/browser/overlays/ui_bundled/web_content_area/spinners/spinning_overlay_view.h](//src/ios/chrome/browser/overlays/ui_bundled/web_content_area/spinners/spinning_overlay_view.h)<br>[ios/chrome/browser/shared/ui/elements/home_waiting_view.h](//src/ios/chrome/browser/shared/ui/elements/home_waiting_view.h)<br>[ios/chrome/browser/intelligence/ui/gradient_activity_indicator_view.h](//src/ios/chrome/browser/intelligence/ui/gradient_activity_indicator_view.h) |

> Source page:
> [`iOS-system` (`2786:13336`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2786-13336)
> — contains showcase frame
> [`Core-components/progress-indicator` (`37321:20334`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=37321-20334)
> (status badge: `FULLY LAUNCHED`) and UX guidance frame
> [`🚧 Guidance/Progress-indicator` (`3386:439`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=3386-439).
> The main component set `Progress-indicator` (`3356:22133`) lives in Admin Core
> container
> [`4095:15625`](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=4095-15625&m=dev).
>
> `UIActivityIndicatorView` is provided by Apple's UIKit framework. Bling
> provides factory helpers (`GetMediumUIActivityIndicatorView()`,
> `GetLargeUIActivityIndicatorView()`) in
> [uikit_ui_util.mm](//src/ios/chrome/browser/shared/ui/util/uikit_ui_util.mm),
> table cell trailing/leading integration via
> [activity_indicator_content_configuration.mm](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/activity_indicator_content_configuration.mm)
> and
> [activity_indicator_content_view.mm](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/activity_indicator_content_view.mm)
> (used by
> [settings_check_item.mm](//src/ios/chrome/browser/settings/ui_bundled/cells/settings_check_item.mm)),
> full-view modal overlays via
> [activity_overlay_view.mm](//src/ios/chrome/browser/shared/ui/elements/activity_overlay_view.mm),
> [activity_overlay_view_controller.mm](//src/ios/chrome/browser/shared/ui/elements/activity_overlay_view_controller.mm),
> [activity_overlay_coordinator.mm](//src/ios/chrome/browser/shared/ui/elements/activity_overlay_coordinator.mm),
> and
> [spinning_overlay_view.mm](//src/ios/chrome/browser/overlays/ui_bundled/web_content_area/spinners/spinning_overlay_view.mm),
> and button-embedded spinners via
> `UIButtonConfiguration.showsActivityIndicator` in
> [chrome_button.mm](//src/ios/chrome/common/ui/util/chrome_button.mm)
> (`PrimaryButtonImageSpinner`),
> [button_stack_view_controller.mm](//src/ios/chrome/common/ui/button_stack/button_stack_view_controller.mm),
> and
> [table_view_text_button_item.mm](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_text_button_item.mm).
> Legacy Material Components (`MDCActivityIndicator` / `MDCProgressView`) have
> been completely removed from `ios/chrome/`. Neither SwiftUI `ProgressView` nor
> `UIRefreshControl` is currently used in `ios/chrome/` (pull-to-refresh uses
> custom
> [overscroll_actions_view.h](//src/ios/chrome/browser/overscroll_actions/ui_bundled/overscroll_actions_view.h)).
> Determinate progress bars are implemented separately via
> [toolbar_progress_bar.h](//src/ios/chrome/browser/toolbar/legacy/ui_bundled/toolbar_progress_bar.h)
> (`UIProgressView` subclass), `UIProgressView` (e.g.,
> [download_list_table_view_cell_content_view.mm](//src/ios/chrome/browser/download/ui/download_list/download_list_table_view_cell_content_view.mm),
> [safe_mode_view_controller.mm](//src/ios/chrome/browser/safe_mode/ui_bundled/safe_mode_view_controller.mm)),
> and
> [radial_progress_view.h](//src/ios/chrome/browser/download/ui/radial_progress_view.h).

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes:

- `Progress-indicator` (`3356:22133`): `Size` (Large | Small) × boolean property
  `Label` (False | True) + text property `labelText` (`"Status..."`).

| Feature / Variant                        | Figma Component                                                                                                 | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                |
| :--------------------------------------- | :-------------------------------------------------------------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Small / Medium Spinner (Default)**     | `Size=Small` (`3356:22132`), `Label=False`                                                                      | `UIActivityIndicatorViewStyleMedium` via `[[UIActivityIndicatorView alloc] init]` or `GetMediumUIActivityIndicatorView()` ([uikit_ui_util.mm](//src/ios/chrome/browser/shared/ui/util/uikit_ui_util.mm)). Default style of `ActivityIndicatorContentConfiguration`, `BarButtonActivityIndicator`, `PromoStyleViewController`, and navigation bar custom views (e.g., [card_unmask_prompt_view_controller.mm](//src/ios/chrome/browser/autofill/ui_bundled/card_unmask_prompt_view_controller.mm), [drive_file_picker_table_view_controller.mm](//src/ios/chrome/browser/drive_file_picker/ui/drive_file_picker_table_view_controller.mm)).                                                                                                                                                                                                                                                 |
| **Large Spinner (Default)**              | `Size=Large` (`2396:2846`), `Label=False`                                                                       | `UIActivityIndicatorViewStyleLarge` via `GetLargeUIActivityIndicatorView()` ([uikit_ui_util.mm](//src/ios/chrome/browser/shared/ui/util/uikit_ui_util.mm)). Used by `ActivityOverlayView`, `SpinningOverlayView`, `AlertViewController` ([alert_view_controller.mm](//src/ios/chrome/browser/alert_view/ui_bundled/alert_view_controller.mm)), `ShareDownloadOverlayViewController` ([share_download_overlay_view_controller.mm](//src/ios/chrome/browser/sharing/ui_bundled/share_download_overlay_view_controller.mm)), and `EnhancedCalendarViewController` ([enhanced_calendar_view_controller.mm](//src/ios/chrome/browser/intelligence/enhanced_calendar/ui/enhanced_calendar_view_controller.mm)).                                                                                                                                                                                  |
| **Scaled Favicon-Slot Spinner**          | *(Not modeled)*                                                                                                 | `UIActivityIndicatorViewStyleMedium` scaled by `CGAffineTransformScale(..., 0.75, 0.75)` (`kIndicatorScale`) and tinted `kBlueColor` in `TableViewLoadingView` ([table_view_loading_view.mm](//src/ios/chrome/browser/shared/ui/table_view/table_view_loading_view.mm)), `GridCell` ([grid_cell.mm](//src/ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_cell.mm)), `TabStripTabCell` ([tab_strip_tab_cell.mm](//src/ios/chrome/browser/tab_switcher/tab_strip/ui/tab_strip_tab_cell.mm)), and `PinnedCell` ([pinned_cell.mm](//src/ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/pinned_tabs/pinned_cell.mm)).                                                                                                                                                                                                                                                       |
| **With Status Label**                    | `Label=True` with `labelText` (`"Status..."`), horizontal spinner-leading layout (`37321:20358`, `37321:20360`) | *(No single shared horizontal spinner+label component)* — Surfaces compose `UIActivityIndicatorView` + `UILabel` in ad-hoc layouts: vertical stack in `TableViewLoadingView` and `EnterpriseLoadingScreenViewController` ([enterprise_loading_screen_view_controller.mm](//src/ios/chrome/app/enterprise_loading_screen_view_controller.mm)); title/subtitle-leading + spinner-trailing in `TableViewActivityIndicatorHeaderFooterView` ([table_view_activity_indicator_header_footer_item.mm](//src/ios/chrome/browser/shared/ui/table_view/cells/table_view_activity_indicator_header_footer_item.mm)); label above spinner on scrim in `SpinningOverlayView`; horizontal spinner-leading in `FormSuggestionLabel` ([form_suggestion_label.mm](//src/ios/chrome/browser/autofill/form_input_accessory/ui/form_suggestion_label.mm)).                                                     |
| **Button-Embedded Loading Spinner**      | *(Not modeled in `3356:22133`; shown in guidance screenshot `3386:452`)*                                        | `UIButtonConfiguration.showsActivityIndicator = YES` in `ChromeButton` (`PrimaryButtonImageSpinner` via `ButtonStackConfiguration.loading`), `TableViewTextButtonItem.showsActivityIndicator`, and feature buttons ([composebox_input_plate_view_controller.mm](//src/ios/chrome/browser/composebox/ui/composebox_input_plate_view_controller.mm), [page_action_menu_view_controller.mm](//src/ios/chrome/browser/intelligence/page_action_menu/ui/page_action_menu_view_controller.mm)). Legacy sign-in buttons overlay a centered `UIActivityIndicatorView` on top of the button ([account_picker_confirmation_screen_view_controller.mm](//src/ios/chrome/browser/account_picker/ui_bundled/account_picker_confirmation/account_picker_confirmation_screen_view_controller.mm), [signin_promo_view.mm](//src/ios/chrome/browser/authentication/ui_bundled/cells/signin_promo_view.mm)). |
| **Full-Screen / Scrim Activity Overlay** | *(Not modeled)*                                                                                                 | `ActivityOverlayView` / `ActivityOverlayViewController` / `ActivityOverlayCoordinator` (non-cancellable `kScrimBackgroundColor` scrim + large spinner, `0.3s` fade-in) and `SpinningOverlayView` (optional label + tap-to-cancel over `kGrey800Color` @ 60% alpha).                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                        |
| **Table Row Accessory / Header Spinner** | *(Not modeled)*                                                                                                 | `ActivityIndicatorContentConfiguration` + `ActivityIndicatorCellContentView` hosted in `TableViewCellContentConfiguration.trailingConfiguration` (e.g., `SettingsCheckItem`), and `TableViewActivityIndicatorHeaderFooterItem` for section headers (e.g., [recent_tabs_table_view_controller.mm](//src/ios/chrome/browser/recent_tabs/ui/recent_tabs_table_view_controller.mm)).                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                           |
| **Delayed-Appearance Spinner**           | *(Not modeled)*                                                                                                 | `HomeWaitingView` ([home_waiting_view.mm](//src/ios/chrome/browser/shared/ui/elements/home_waiting_view.mm)) delays spinner creation by `0.5s` via `dispatch_after` to avoid flashing on fast loads.                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       |
| **Multi-Color AI / Brand Spinner**       | *(Not modeled)*                                                                                                 | `GradientActivityIndicatorView` ([gradient_activity_indicator_view.mm](//src/ios/chrome/browser/intelligence/ui/gradient_activity_indicator_view.mm)) renders a `24×24pt` conic-gradient circular arc (`kBlue500Color`, `kRed500Color`, `kYellow500Color`, `kGreen500Color`) in `IntelligenceHeaderView`.                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                  |
| **Animating / Stopped States**           | *(Static radial frame only)*                                                                                    | `UIActivityIndicatorView`: `startAnimating` / `stopAnimating` with `hidesWhenStopped = YES` (default) or `NO`; `ActivityIndicatorContentConfiguration.animating` (default `YES`). `AlertViewController` and `ButtonStackViewController` transition from spinner to a confirmation checkmark on completion.                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 |
| **Pull-to-Refresh Control**              | *(Referenced in guidance `3386:454` only; not modeled)*                                                         | *(No `UIRefreshControl`)* — Web content pull-to-refresh uses custom `OverscrollActionsView` ([overscroll_actions_view.h](//src/ios/chrome/browser/overscroll_actions/ui_bundled/overscroll_actions_view.h)).                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

| Design Attribute                                         | Figma Design Token                                                                                                                                                                                                                                                                                      | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                        |
| :------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | :--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Spinner Color (Default)**                              | `bling/sys/text/tertiary`<br>(`#3C3C4399` — `rgba(60, 60, 67, 0.60)`)                                                                                                                                                                                                                                   | UIKit system adaptive gray when `UIActivityIndicatorView.color == nil` (default in `ActivityOverlayView`, `ActivityIndicatorContentConfiguration`, `BarButtonActivityIndicator`, `SpinningOverlayView`, `AlertViewController`). Note: `kTextTertiaryColor` ([text_tertiary_color.colorset](//src/ios/chrome/common/ui/colors/resources/Assets.xcassets/text_tertiary_color.colorset/Contents.json): `#3C3C43` @ `0.60` light / `#EBEBF5` @ `0.30` dark) is never assigned to any spinner in Bling.                                 |
| **Spinner Color (Chrome Blue Override)**                 | *(Not modeled)*                                                                                                                                                                                                                                                                                         | `kBlueColor` ([blue_color.colorset](//src/ios/chrome/common/ui/colors/resources/Assets.xcassets/blue_color.colorset/Contents.json): `#1A73E8` light / `#8AB4F8` dark, Display P3) in `TableViewLoadingView`, `TableViewActivityIndicatorHeaderFooterView`, `HomeWaitingView`, `GridCell`, `TabStripTabCell`, and `PinnedCell`.                                                                                                                                                                                                     |
| **Spinner Color (Button / Secondary / Brand Overrides)** | *(Not modeled)*                                                                                                                                                                                                                                                                                         | `kSolidButtonTextColor` ([solid_button_text_color.colorset](//src/ios/chrome/common/ui/colors/resources/Assets.xcassets/solid_button_text_color.colorset/Contents.json): `#FFFFFF` light / `#202124` dark) in `ChromeButton` (`PrimaryButtonImageSpinner`) and sign-in buttons; `kSolidWhiteColor` (`#FFFFFF`) in `TableViewTextButtonItem`; `kTextSecondaryColor` in `AccountMenuViewController`; Google 4-color gradient (`kBlue500Color`/`kRed500Color`/`kYellow500Color`/`kGreen500Color`) in `GradientActivityIndicatorView`. |
| **Small / Medium Spinner Size**                          | `Size=Small` (`3356:22132`): `22×22px`<br>8 radial spokes (`3×7px`, `1.5px` corner radius)                                                                                                                                                                                                              | `UIActivityIndicatorViewStyleMedium`: `20×20pt` UIKit intrinsic size (8 radial spokes, system-drawn). Scaled to `~15×15pt` (`kIndicatorScale = 0.75`) in `TableViewLoadingView` and tab cells. `ActivityIndicatorContentConfiguration` reserves a fixed `30×30pt` (`kViewSize = 30`) host box centering the `20×20pt` spinner.                                                                                                                                                                                                     |
| **Large Spinner Size**                                   | `Size=Large` (`2396:2846`): `30×30px`<br>8 radial spokes (`4×10px`, `4px` corner radius)                                                                                                                                                                                                                | `UIActivityIndicatorViewStyleLarge`: `37×37pt` UIKit intrinsic size (8 radial spokes, system-drawn).                                                                                                                                                                                                                                                                                                                                                                                                                               |
| **Spoke Opacity Gradient**                               | 8 steps: `100%`, `87%`, `75%`, `63%`, `51%`, `39%`, `27%`, `15%`                                                                                                                                                                                                                                        | UIKit system-rendered radial fade animation on `UIActivityIndicatorView` (non-customizable).                                                                                                                                                                                                                                                                                                                                                                                                                                       |
| **AI Gradient Spinner Geometry**                         | *(Not modeled)*                                                                                                                                                                                                                                                                                         | `GradientActivityIndicatorView`: `24×24pt` intrinsic size (`kDefaultViewSize`), `2pt` round-capped stroke (`kDefaultLineWidth`), `4.0s` keyframed variable-speed arc + rotation cycle (`kCycleDuration`).                                                                                                                                                                                                                                                                                                                          |
| **Spinner-to-Label Gap**                                 | `bling/shape/spacing/8` (`8px`, horizontal)                                                                                                                                                                                                                                                             | No single standard: `30pt` vertical (`kStackViewVerticalSpacing`) in `TableViewLoadingView`; `12pt` horizontal (`kTableViewSubViewHorizontalSpacing`) in `TableViewActivityIndicatorHeaderFooterView`; `60pt` vertical offset from center (`kOverlayLabelCenterOffset`) in `SpinningOverlayView`; `4pt` (`kCustomImagePadding`) inside `ChromeButton`; system `UIStackViewSpacingUseSystem` + custom spacer in `EnterpriseLoadingScreenViewController`.                                                                            |
| **Status Label Typography**                              | `Body/Large (Regular)`:<br>`bling/font/font-family/default` (`SF Pro`), `400` (`bling/font/font-weight/regular`), `17px` (`bling/font/font-size/body/body-large`), line-height `22px` (`bling/font/line-height/body/body-large`), tracking `-0.43px` (`bling/font/letter-spacing/body/body-large-wide`) | Varies by wrapper: `UIFontTextStyleBody` (`17pt` at default Dynamic Type) in `TableViewLoadingView` and `EnterpriseLoadingScreenViewController`; `UIFontTextStyleHeadline` (`17pt` semibold) in `SpinningOverlayView`, `ShareDownloadOverlayViewController`, and `TableViewActivityIndicatorHeaderFooterView` title (`UIFontTextStyleFootnote` `13pt` for subtitle); `UIFontTextStyleFootnote` in `FormSuggestionLabel`.                                                                                                           |
| **Status Label Color**                                   | `bling/sys/text/tertiary`<br>(`#3C3C4399`)                                                                                                                                                                                                                                                              | Varies by wrapper: hardcoded `[UIColor grayColor]` in `TableViewLoadingView`; `kTextSecondaryColor` (`rgba(13,13,15,0.66)` light / `rgba(235,235,245,0.60)` dark) in `EnterpriseLoadingScreenViewController`, `FormSuggestionLabel`, and `TableViewActivityIndicatorHeaderFooterView` subtitle; `[UIColor whiteColor]` with `[UIColor blackColor]` `{0, 1}` shadow in `SpinningOverlayView` and `ShareDownloadOverlayViewController`.                                                                                              |
| **Overlay Scrim Background**                             | *(Not modeled)*                                                                                                                                                                                                                                                                                         | `ActivityOverlayView`: `kScrimBackgroundColor` ([scrim_background_color.colorset](//src/ios/chrome/common/ui/colors/resources/Assets.xcassets/scrim_background_color.colorset/Contents.json): `#000000` @ `0.40` alpha), animated over `0.3s`. `SpinningOverlayView`: `kGrey800Color` (`#3C4043` light / `#F1F3F4` dark) @ `0.60` alpha. `ShareDownloadOverlayViewController`: `[UIColor darkGrayColor]` @ `0.60` alpha.                                                                                                           |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. Intrinsic size divergence between Figma and UIKit `UIActivityIndicatorView`

- **Figma**: Models `Size=Small` at `22×22px` and `Size=Large` at `30×30px`.
- **Bling (iOS)**: Native `UIActivityIndicatorView` has fixed, non-resizable
  intrinsic sizes of `20×20pt` for `UIActivityIndicatorViewStyleMedium` (`2pt`
  smaller than Figma's `Small`) and `37×37pt` for
  `UIActivityIndicatorViewStyleLarge` (`7pt` larger than Figma's `Large`).
  Because UIKit owns spinner rendering, Bling cannot match `22pt` or `30pt`
  without applying a `CGAffineTransformScale` (which Bling only does to shrink
  medium spinners to `~15pt` via `kIndicatorScale = 0.75` in tab cells and
  `TableViewLoadingView`).

### 2. Fixed `30×30pt` host container in `ActivityIndicatorContentConfiguration` clips or overflows `Large` spinners

- **Bling (iOS)**:
  [activity_indicator_content_configuration.mm](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/activity_indicator_content_configuration.mm)
  exposes a configurable `style` property (`UIActivityIndicatorViewStyle`), but
  hardcodes `contentSize` to `CGSizeMake(30, 30)` (`kViewSize = 30`, verified in
  [activity_indicator_content_configuration_unittest.mm](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/activity_indicator_content_configuration_unittest.mm)),
  and
  [activity_indicator_content_view.mm](//src/ios/chrome/browser/shared/ui/table_view/content_configuration/activity_indicator_content_view.mm)
  pins `_widthConstraint` and `_heightConstraint` to
  `[configuration contentSize]`. If a caller sets
  `style = UIActivityIndicatorViewStyleLarge` (`37×37pt`), the spinner exceeds
  its `30×30pt` container bounds.
- Additionally, `ActivityIndicatorCellContentView.applyConfiguration` only
  assigns `_activityIndicator.color` when `_configuration.color != nil`, so
  reusing a cell previously tinted with a custom color fails to reset
  `_activityIndicator.color` back to `nil` (UIKit default).

### 3. Fragmented spinner tinting across Bling surfaces (Default gray vs. Chrome Blue vs. custom colors)

- **Figma**: Specifies a single neutral semantic color,
  `bling/sys/text/tertiary` (`#3C3C4399`), for both spinner spokes and status
  text.
- **Bling (iOS)**: No app-wide `UIActivityIndicatorView.appearance` override
  exists in
  [appearance_customization.mm](//src/ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm).
  Instead, callers split across multiple color treatments: UIKit system gray
  (`color = nil`) in overlays, bars, alerts, and table cells; Chrome Blue
  (`kBlueColor`) in `TableViewLoadingView`,
  `TableViewActivityIndicatorHeaderFooterView`, `HomeWaitingView`, and tab
  strip/grid cells; `kSolidButtonTextColor` / `kSolidWhiteColor` inside primary
  buttons; `kTextSecondaryColor` in `AccountMenuViewController`; and a 4-color
  Google brand gradient in `GradientActivityIndicatorView`.

### 4. No shared horizontal spinner-with-label component

- **Figma**: Models `Label=True` directly on `Progress-indicator` as a compact
  horizontal row (`8px` gap, leading spinner + trailing `Body/Large` label).
- **Bling (iOS)**: No reusable component implements this horizontal
  spinner-leading + label-trailing composition. Existing shared wrappers use
  incompatible layouts: `TableViewLoadingView` stacks vertically with `30pt`
  spacing and hardcoded `[UIColor grayColor]`;
  `TableViewActivityIndicatorHeaderFooterView` puts title/subtitle on the
  leading edge and the spinner on the trailing edge; and `SpinningOverlayView`
  floats a centered headline label `60pt` above the spinner.

### 5. Accessibility gaps across shared overlay and table spinner wrappers

- **`ActivityOverlayView`**
  ([activity_overlay_view.mm](//src/ios/chrome/browser/shared/ui/elements/activity_overlay_view.mm)):
  Blocks taps visually over a `kScrimBackgroundColor` scrim, but does **not**
  set `accessibilityViewIsModal = YES`, does **not** set an
  `accessibilityLabel`, and does **not** post
  `UIAccessibilityScreenChangedNotification` (unlike `SpinningOverlayView`,
  which does both). VoiceOver focus can therefore navigate to obscured controls
  behind the overlay.
- **Dynamic Type & stale reuse**: `TableViewLoadingView`,
  `TableViewActivityIndicatorHeaderFooterView`, `SpinningOverlayView`, and
  `ShareDownloadOverlayViewController` do not set
  `adjustsFontForContentSizeCategory = YES` on their status labels, so text does
  not resize live when Dynamic Type changes while loading.
- **`SettingsCheckItem` + `ActivityIndicatorContentConfiguration`**:
  [settings_check_item.mm](//src/ios/chrome/browser/settings/ui_bundled/cells/settings_check_item.mm)
  sets `cell.isAccessibilityElement = YES` and constructs `accessibilityLabel`
  only from `text` and `detailText`, while `ActivityIndicatorCellContentView`
  does not expose an `accessibilityValue`, hiding the active spinner state from
  VoiceOver unless the caller embeds status copy in `detailText`.
- **`TableViewLoadingView` implementation quirks**:
  [table_view_loading_view.mm](//src/ios/chrome/browser/shared/ui/table_view/table_view_loading_view.mm)
  adds `_activityIndicator` directly to `self` before immediately moving it into
  `verticalStack`, calls `[_activityIndicator startAnimating]` twice, and uses
  non-semantic `[UIColor grayColor]` for `messageLabel`.

### 6. Duplicate modal spinner overlays (`ActivityOverlayView` vs. `SpinningOverlayView` vs. `ShareDownloadOverlayViewController`)

- **Bling (iOS)**: Three separate full-screen scrim + large spinner overlays
  coexist with diverging scrim colors (`kScrimBackgroundColor` vs.
  `kGrey800Color` @ 0.6 alpha vs. `darkGrayColor` @ 0.6 alpha), fade animations
  (`0.3s` vs. instant), cancellation affordances, and VoiceOver modal behavior.
  Notably, `SpinningOverlayView`'s `kGrey800Color` resolves to `#F1F3F4` in dark
  mode, turning its scrim light-gray behind white text (`[UIColor whiteColor]`)
  in dark mode and hurting contrast.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. Figma guidance is marked WIP, references iOS 18, and links to the wrong documentation node

- The guidance frame `🚧 Guidance/Progress-indicator` (`3386:439`) retains a
  work-in-progress prefix (`🚧`) and an `INHERITED FROM iOS18` badge, and its
  usage example (`3386:452`) shows a spinner embedded inside a primary button (a
  pattern not modeled in `Progress-indicator` `3356:22133`).
- In Figma, the main `Progress-indicator` component's `Documentation` link
  points to node `2812:7592`, which is the `Status-bar` component set rather
  than Progress Indicator documentation.

### 2. Pull-to-refresh guidance has no matching Figma component or `UIRefreshControl` usage in Bling

- `🚧 Guidance/Progress-indicator` (`3386:454`) highlights iOS refresh controls
  (*"A refresh control lets people immediately reload content, typically in a
  table view"*), carried over from Apple HIG. However, neither the Figma design
  kit nor `ios/chrome/` uses `UIRefreshControl` — Chrome iOS implements
  pull-to-refresh on web pages via custom `OverscrollActionsView`
  ([overscroll_actions_view.mm](//src/ios/chrome/browser/overscroll_actions/ui_bundled/overscroll_actions_view.mm)).

### 3. Unmodeled specialized spinners and completion transitions

- Figma models only static standalone `Small` and `Large` radial spinners (with
  or without a trailing text label). It does not model button-embedded loading
  spinners (`ChromeButton` `PrimaryButtonImageSpinner` /
  `UIButtonConfiguration.showsActivityIndicator`), spinner-to-checkmark
  completion transitions (`AlertViewController`, `ButtonStackViewController`),
  the `0.5s` delayed-appearance pattern (`HomeWaitingView`), or the multi-color
  AI gradient indicator (`GradientActivityIndicatorView`).

### 4. Minor Figma layer-naming inconsistencies in radial spokes

- In both `Size=Large` (`2396:2846`) and `Size=Small` (`3356:22132`), the final
  spoke layer is named `325` instead of `315` (for 8 spokes at `45°`
  increments), and in `Size=Small` the spoke layer names (`325`, `270`, `225`,
  `180`) do not match their geometric clock positions relative to `Size=Large`.
  Visual output is unaffected, and UIKit renders spokes natively in code.

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- **Communicate ongoing indeterminate work**: Use a spinner when an operation or
  content load has an unknown duration so people know the app has not stalled.
  Prefer a determinate progress bar only when completion percentage can be
  measured accurately.
- **Keep indicators moving**: Keep the spinner animating continuously while the
  task is actively running so users know work is still in progress; hide or
  replace the spinner as soon as the task completes or fails.
- **Never morph between spinner and bar styles**: Do not transition an
  indeterminate circular spinner into a linear progress bar mid-operation, as
  the abrupt shape and size change disrupts the interface and confuses users.
- **Use consistent placement**: Display the spinner in a predictable location
  tied to the affected surface — inside a triggered primary button, centered in
  a loading sheet or list container, in a navigation bar action slot, or on the
  trailing edge of a specific list row.
- **Add concise status context when helpful**: Pair the spinner with a short,
  accurate status label (or an explanation of how to cancel a blocking overlay)
  whenever the cause of the wait is not obvious from surrounding UI.
- **Avoid visual flicker on fast operations**: For brief background waits that
  often resolve almost immediately, delay displaying the spinner briefly so
  users do not see a distracting flash.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **Prefer native `UIActivityIndicatorView` helpers**: Use
  `GetMediumUIActivityIndicatorView()` (`UIActivityIndicatorViewStyleMedium`)
  for inline rows, navigation bars, and compact surfaces, and
  `GetLargeUIActivityIndicatorView()` (`UIActivityIndicatorViewStyleLarge`) for
  centered page/overlay loading states. Reserve `GradientActivityIndicatorView`
  for Intelligence/AI surfaces and
  `UIButtonConfiguration.showsActivityIndicator` (or `ChromeButton` with
  `PrimaryButtonImageSpinner` / `ButtonStackConfiguration.loading`) for
  in-button loading states.
- **Keep default adaptive coloring unless brand contrast requires an override**:
  Leave `UIActivityIndicatorView.color = nil` on standard light/dark surfaces so
  UIKit manages contrast automatically; override with `kSolidButtonTextColor`
  inside filled buttons or `kBlueColor` only where matching existing Chrome
  surfaces (such as tab loading slots). Avoid non-semantic colors like
  `[UIColor grayColor]` or dark-mode-inverting scrims like `kGrey800Color`.
- **VoiceOver announcements & modal trapping**:
  - For full-screen blocking overlays (`ActivityOverlayView`,
    `SpinningOverlayView`), set `accessibilityViewIsModal = YES`, provide a
    localized loading `accessibilityLabel`, and post
    `UIAccessibilityScreenChangedNotification` on appearance so VoiceOver
    announces the loading state and cannot swipe behind the scrim.
  - Inside aggregated table cells (`TableViewCell` with
    `ActivityIndicatorContentConfiguration`), include localized progress text in
    the cell's `accessibilityLabel` or `accessibilityValue` since
    `isAccessibilityElement = YES` suppresses the child indicator's default
    VoiceOver label.
  - When replacing a button title with a spinner, disable the button and set a
    localized `accessibilityLabel` describing the in-progress action (as in
    [account_picker_confirmation_screen_view_controller.mm](//src/ios/chrome/browser/account_picker/ui_bundled/account_picker_confirmation/account_picker_confirmation_screen_view_controller.mm)).
- **Dynamic Type & Reduce Motion**: Always set
  `adjustsFontForContentSizeCategory = YES` on accompanying status `UILabel`s
  using semantic `UIFontTextStyle` fonts (`UIFontTextStyleBody` or
  `UIFontTextStyleFootnote`). For custom Core Animation spinners such as
  `GradientActivityIndicatorView`, verify
  `UIAccessibilityIsReduceMotionEnabled()` behavior so motion-sensitive users
  are respected.
- **Keyboard & touch blocking**: Blocking overlays must intercept taps
  immediately on insertion (using a clear-to-scrim background color animation
  rather than container `alpha = 0`, as documented in `ActivityOverlayView`) and
  suppress underlying keyboard shortcuts while an operation cannot be
  interrupted.

### 3. Icon Usage Guidelines

- **Spinners are animated status controls, not static icons**: Do not substitute
  static SF Symbols or vector images for a loading state; use
  `UIActivityIndicatorView` (or `GradientActivityIndicatorView` for AI branding)
  so platform animation cadence and accessibility traits are preserved.
- **Replacing icons in-place during loading**: When a spinner temporarily
  replaces a favicon (such as in tab cells), a button icon, or a row status icon
  (such as in `SettingsCheckItem` or `AlertViewController` transitioning to a
  confirmation checkmark), center the spinner within the same layout slot and
  bounding box (`kViewSize = 30` in `ActivityIndicatorContentConfiguration` or
  scaled `0.75` for favicon slots) to prevent layout shift when the state
  resolves.
