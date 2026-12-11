# Top App Bar Spec (Bling)

This document maps the specifications of the **Top App Bar** (Navigation bar in
Bling Figma) component across Figma and code.

______________________________________________________________________

## Overview

The **Top App Bar** (Navigation bar) sits at the top of a screen or modal sheet
to orient users within a view hierarchy, display the current screen title or
branding, and host leading and trailing navigation controls or an integrated
search field. On iOS (Bling), Chrome delegates navigation bar rendering, scroll
edge transitions, and iOS 26 Liquid Glass button chrome to native UIKit
(`UINavigationController`, `UINavigationBar`, `UINavigationItem`, and
`UIBarButtonItem`), wrapped by shared navigation controllers
(`TableViewNavigationController`, `SettingsNavigationController`) and reusable
title views (`BrandedNavigationItemTitleView`).

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 |
| :----------------- | :---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Navigation-bar-iOS`<br>`Navigation-Controls`<br>`.base-symbols-toolbar`<br>`.base.fab-button-icon`                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                           | `UINavigationController`<br>`UINavigationBar`<br>`UINavigationItem`<br>`UIBarButtonItem`<br>`TableViewNavigationController`<br>`SettingsNavigationController`<br>`BrandedNavigationItemTitleView`                                                                                                                                                                                                                                                                                                                                                                                                                                                                           |
| **Source Files**   | [Figma Link: `Navigation-bar-iOS` (`2601:10579`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2601-10579&m=dev)<br>[Figma Link: `Navigation-Controls` (`19680:39548`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=19680-39548&m=dev)<br>[Figma Link: `.base-symbols-toolbar` (`20133:22720`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=20133-22720&m=dev)<br>[Figma Link: `.base.fab-button-icon` (`19985:44152`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=19985-44152&m=dev) | UIKit (`UINavigationController`, `UINavigationBar`, `UINavigationItem`, `UIBarButtonItem`) — [Apple UIKit Navigation Bars](https://developer.apple.com/documentation/uikit/uinavigationbar)<br>[ios/chrome/browser/shared/ui/table_view/table_view_navigation_controller.h](//src/ios/chrome/browser/shared/ui/table_view/table_view_navigation_controller.h)<br>[ios/chrome/browser/settings/ui_bundled/settings_navigation_controller.h](//src/ios/chrome/browser/settings/ui_bundled/settings_navigation_controller.h)<br>[ios/chrome/common/ui/elements/branded_navigation_item_title_view.h](//src/ios/chrome/common/ui/elements/branded_navigation_item_title_view.h) |

> Source page:
> [Navigation bar & Toolbar (`2786:2903`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2786-2903)
> (contains showcase frames `Core-components/Navigation-bar` `2786:2942` for
> `Navigation-bar-iOS`, `Core-components/Navigation-bar` `23357:97464` titled
> `Toolbar` for `Navigation-Controls`, and `Guidance/Navigation-bar`
> `2878:6393`). Main components live in the Admin Core containers
> [Navigation-bar (`4095:15399`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=4095-15399&m=dev)
> and
> [Navigation Toolbar (`20133:66692`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=20133-66692&m=dev).
>
> Related Bling implementations & helpers:
> [table_view_navigation_controller.mm](//src/ios/chrome/browser/shared/ui/table_view/table_view_navigation_controller.mm),
> [settings_navigation_controller.mm](//src/ios/chrome/browser/settings/ui_bundled/settings_navigation_controller.mm),
> [settings_root_table_view_controller.mm](//src/ios/chrome/browser/settings/ui_bundled/settings_root_table_view_controller.mm),
> [settings_table_view_controller.mm](//src/ios/chrome/browser/settings/ui_bundled/settings_table_view_controller.mm),
> [appearance_customization.mm](//src/ios/chrome/browser/appearance/ui_bundled/appearance_customization.mm),
> [branded_navigation_item_title_view.mm](//src/ios/chrome/common/ui/elements/branded_navigation_item_title_view.mm),
> [create_password_manager_title_view.mm](//src/ios/chrome/browser/passwords/ui/create_password_manager_title_view.mm),
> [page_info_navigation_item_title_view.mm](//src/ios/chrome/browser/page_info/ui/page_info_navigation_item_title_view.mm),
> [bookmark_navigation_controller.mm](//src/ios/chrome/browser/bookmarks/ui_bundled/bookmark_navigation_controller.mm),
> [infobar_modal_overlay_coordinator.mm](//src/ios/chrome/browser/overlays/ui_bundled/infobar_modal/infobar_modal_overlay_coordinator.mm),
> [page_action_menu_view_controller.mm](//src/ios/chrome/browser/intelligence/page_action_menu/ui/page_action_menu_view_controller.mm),
> [incognito_interstitial_view_controller.mm](//src/ios/chrome/browser/incognito_interstitial/ui_bundled/incognito_interstitial_view_controller.mm),
> [gemini_web_modal_coordinator.mm](//src/ios/chrome/browser/intelligence/bwg/coordinator/gemini_web_modal_coordinator.mm),
> [credential_export_view_controller.mm](//src/ios/chrome/browser/credential_exchange/ui/credential_export_view_controller.mm),
> [inactive_tabs_view_controller.mm](//src/ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/inactive_tabs/inactive_tabs_view_controller.mm),
> and
> [semantic_color_names.h](//src/ios/chrome/common/ui/colors/semantic_color_names.h).

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes:

- **`Navigation-bar-iOS`** (`2601:10579`, component set): `Type` (`Default` |
  `Large title` | `Compact` | `Modal Stack` | `Scroll compact` |
  `Scroll default`), plus per-variant boolean properties:
  - `Type=Default`: `cardTopContainer` (`false`), `modalStack` (`true`), `scrim`
    (`true`), `search` (`true`).
  - `Type=Large title`: `cardTopContainer` (`false`), `hideFullContent`
    (`true`), `modalStack` (`true`), `scrim` (`true`), `search` (`true`),
    `statusBar` (`true`).
  - `Type=Compact` / `Type=Scroll compact`: no additional top-level booleans.
  - `Type=Modal Stack`: `scrim` (`true`), `statusBar` (`true`).
  - `Type=Scroll default`: `hideFullContent` (`true`), `search` (`true`),
    `shareBar` (`false`), `statusBar` (`true`).
- **`Navigation-Controls`** (`19680:39548`, component set): `Variant` (`Default`
  | `Default title` | `Default left` | `Default left alternative` |
  `Large title` | `Compact large` | `Large symbols` | `Chrome logo`), plus
  per-variant boolean properties (`grabber`, `url`, `titleAndControls`,
  `controls`, `buttons`, `lhsFab`, `lhsSmallButton`, `rhsFab`, `rhsSmallButton`,
  `rhsIcon`, `title`, `subtitle`, `chromeLogo`).
- **`.base-symbols-toolbar`** (`20133:22720`, standalone component): no variant
  axes; boolean properties `showIcon2` (`true`) × `showIcon3` (`true`) ×
  `showIcon4` (`true`) × `showIcon5` (`true`). (`icon 1` is always visible.)
- **`.base.fab-button-icon`** (`19985:44152`, component set): `Mode` (`Light` |
  `Dark`) × `State` (`Default` | `Disabled` | `Destructive` |
  `Destructive-tinted` | `Tertiary`) × `Tinted` (`False` | `True` —
  `Tinted=True` only provides `Default` and `Disabled`), plus `Instance`
  (instance swap). Note: the `Mode` axis is redundant with Figma variable modes
  and should be removed.

| Feature / Variant                           | Figma Component                                                                                                                                                                | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                            |
| :------------------------------------------ | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Inline / standard title bar**             | `Navigation-bar-iOS` (`Type=Default`), `Navigation-Controls` (`Variant=Default`, `Variant=Default title`)                                                                      | `UINavigationBar` with `prefersLargeTitles = NO` (e.g., `AutofillEditProfileTableViewController`, Infobar modals, `PriceNotificationsViewCoordinator`) or child VC `navigationItem.largeTitleDisplayMode = UINavigationItemLargeTitleDisplayModeNever` (default in `SettingsRootTableViewController`)                                                                                                                  |
| **Large title bar**                         | `Navigation-bar-iOS` (`Type=Large title`), `Navigation-Controls` (`Variant=Large title`)                                                                                       | `UINavigationBar.prefersLargeTitles = YES` (set in `TableViewNavigationController`, `SettingsNavigationController`, `DownloadListTableViewController`, `WhatsNewCoordinator`) with `navigationItem.largeTitleDisplayMode = UINavigationItemLargeTitleDisplayModeAlways` (e.g., `SettingsTableViewController`) or `Automatic`                                                                                           |
| **Compact / sheet header bar**              | `Navigation-bar-iOS` (`Type=Compact`), `Navigation-Controls` (`Variant=Default title`, `Variant=Compact large`)                                                                | `UINavigationBar` inside a modal sheet (`UIModalPresentationFormSheet` / `UISheetPresentationController`), or standalone `UINavigationBar` (`InactiveTabsViewController`, `AutofillAIDatePickerInputView`, `ComposeboxMenuSharedTabsViewController`)                                                                                                                                                                   |
| **Scrolled / translucent blur bar**         | `Navigation-bar-iOS` (`Type=Scroll default`, `Type=Scroll compact`)                                                                                                            | System-managed scroll-edge transition via `UINavigationBar.standardAppearance` vs. `scrollEdgeAppearance` (automatic Liquid Glass / progressive edge fade on iOS 26+; manual scroll-offset opacity interpolation in `IncognitoInterstitialViewController`)                                                                                                                                                             |
| **Transparent bar appearance**              | *(Implicit on `Navigation-Controls` without `Navigation-bar-iOS` backdrop)*                                                                                                    | `[UINavigationBarAppearance configureWithTransparentBackground]` (`PageActionMenuViewController`, `SetUpListShowMoreViewController`), or legacy `setBackgroundImage:[[UIImage alloc] init]` + `shadowImage` (`PasswordsInOtherAppsViewController`)                                                                                                                                                                     |
| **Opaque bar appearance**                   | `Navigation-bar-iOS` (`Type=Default`, `Type=Large title`, `Type=Compact`)                                                                                                      | `[UINavigationBarAppearance configureWithOpaqueBackground]` (guarded to `!@available(iOS 26, *)` in `InfobarModalOverlayCoordinator`), or legacy `navigationBar.translucent = NO` + `barTintColor` (`TOSViewController`, `AgeMismatchLearnMoreViewController`)                                                                                                                                                         |
| **Title + subtitle**                        | `Navigation-Controls` (`Variant=Default`, `Variant=Default left`, `Variant=Default left alternative`, `Variant=Large title`, `Variant=Large symbols` with `subtitle=true`)     | `navigationItem.subtitle` on iOS 26+ (currently used only in `GeminiWebModalCoordinator`); pre-iOS 26 uses a custom `navigationItem.titleView` `UIStackView` (e.g., `CreatePageInfoNavigationItemTitleView` with prompt/URL above title)                                                                                                                                                                               |
| **URL header line**                         | `Navigation-Controls` (`Variant=Default`, `Variant=Chrome logo` with `url=true`)                                                                                               | `CreatePageInfoNavigationItemTitleView(title, site_url)` renders a centered `UIFontTextStyleFootnote` URL label above the title (`PageInfoViewController`, `PageInfoSecurityViewController`, `PageInfoLastVisitedViewController`); `GeminiWebModalCoordinator` places domain in `navigationItem.subtitle` on iOS 26+                                                                                                   |
| **Left-aligned inline title**               | `Navigation-Controls` (`Variant=Default left`, `Variant=Default left alternative`, `Variant=Compact large`)                                                                    | Custom `UILabel` wrapped in `leftBarButtonItem` pre-iOS 26 (`AccountPickerConfirmationScreenViewController`, `ConsistencyDefaultAccountViewController`), or native `navigationItem.title` on iOS 26+ (UIKit aligns modal titles per HIG). No native `Compact large` (34pt title on the same row as trailing buttons) exists in UIKit                                                                                   |
| **Branded logo / icon + title**             | `Navigation-Controls` (`Variant=Default title` with `rhsIcon=true` showing Google Password Manager icon + title; `Variant=Chrome logo` showing centered 30px Chrome logo only) | `BrandedNavigationItemTitleView` assigned to `navigationItem.titleView` (logo + text for Password Manager via `CreatePasswordManagerTitleView`, Google Wallet via `CreateBrandedTitleForWalletSave`, Google Drive/Photos, and `ShareExtensionSheet` Chrome logo + app name). Icon-only Chrome logo without text is not a shared component                                                                              |
| **Leading / trailing icon buttons (FABs)**  | `Navigation-Controls` (`lhsFab`, `rhsFab`) + `.base.fab-button-icon` (`Default` \| `Disabled` \| `Destructive` \| `Destructive-tinted` \| `Tertiary`)                          | `UIBarButtonItem` (`initWithBarButtonSystemItem:UIBarButtonSystemItemClose` / `Done` / `Cancel`, or `initWithImage:` with SF Symbols). UIKit automatically renders iOS 26 circular Liquid Glass capsules around bar button items                                                                                                                                                                                       |
| **Leading / trailing text pill buttons**    | `Navigation-Controls` (`lhsSmallButton`, `rhsSmallButton`)                                                                                                                     | `UIBarButtonItem` (`initWithTitle:style:target:action:` with `UIBarButtonItemStylePlain`, `UIBarButtonItemStyleDone`, or iOS 26 `UIBarButtonItemStyleProminent` in `CredentialExportViewController`)                                                                                                                                                                                                                   |
| **Grouped multi-icon trailing bar**         | `Navigation-Controls` (`Variant=Large symbols`) + `.base-symbols-toolbar` (1–5 icons in one Liquid Glass pill)                                                                 | `navigationItem.rightBarButtonItems` / `leftBarButtonItems` (rare in Bling — used in `PasswordDetailsTableViewController` and `QRGeneratorViewController`). On iOS 26+, UIKit automatically merges adjacent `UIBarButtonItem`s into a shared Liquid Glass pill unless `hidesSharedBackground` / `sharesBackground` is customized                                                                                       |
| **Integrated search field**                 | `Navigation-bar-iOS` (`Type=Default`, `Type=Large title`, `Type=Scroll default` with `search=true`)                                                                            | `navigationItem.searchController = [[UISearchController alloc] initWithSearchResultsController:nil]` with `navigationItem.hidesSearchBarWhenScrolling = NO` (`BookmarksHomeViewController`, `PasswordManagerViewController`, `DownloadListTableViewController`, `DriveFilePickerTableViewController`, `AddLanguageTableViewController`, `SiteSettingsCategoryDetailViewController`, `CountryCodePickerViewController`) |
| **Sheet grabber handle**                    | `Navigation-Controls` (`grabber=true` on `Default`, `Default left`, `Default left alternative`, `Large title`, `Compact large`)                                                | Managed by `UISheetPresentationController.prefersGrabberVisible = YES` (outside `UINavigationBar`), e.g. `DriveFilePickerTableViewController`, `GeminiContextualCueSettingsCoordinator`, `SendTabToSelfCoordinator`                                                                                                                                                                                                    |
| **Modal card stack & scrim**                | `Navigation-bar-iOS` (`Type=Modal Stack`, plus `modalStack`/`cardTopContainer`/`scrim` booleans)                                                                               | System-rendered by UIKit page-sheet presentation (`UIModalPresentationPageSheet` / `UIModalPresentationFormSheet`), not part of `UINavigationBar`                                                                                                                                                                                                                                                                      |
| **Tab Group share bar**                     | `Navigation-bar-iOS` (`Type=Scroll default` with `shareBar=true`)                                                                                                              | Custom Tab Group UI outside standard `UINavigationBar`                                                                                                                                                                                                                                                                                                                                                                 |
| **Back button & navigation stack**          | *(Not modeled explicitly — uses generic `lhsFab` `+` placeholder)*                                                                                                             | Native `UINavigationController` push/pop back button (`navigationItem.backBarButtonItem` / `hidesBackButton`) with interactive swipe-from-leading-edge pop gesture                                                                                                                                                                                                                                                     |
| **Bar button pull-down menu**               | *(Not modeled in Figma)*                                                                                                                                                       | `[[UIBarButtonItem alloc] initWithImage:menu:]` (e.g., `CredentialExportViewController` `createExportMenuButton`)                                                                                                                                                                                                                                                                                                      |
| **Disabled bar button state**               | `.base.fab-button-icon` (`State=Disabled`) only; not wired into `Navigation-Controls`                                                                                          | `UIBarButtonItem.enabled = NO` (e.g., `SettingsRootTableViewController` `doneButton`, `CredentialExportViewController` `Continue` button)                                                                                                                                                                                                                                                                              |
| **Dark standalone bar (`UIBarStyleBlack`)** | *(Not modeled in Figma)*                                                                                                                                                       | Standalone `UINavigationBar` with `barStyle = UIBarStyleBlack`, `translucent = YES` (`InactiveTabsViewController`)                                                                                                                                                                                                                                                                                                     |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

Native `UINavigationBar` chrome—including iOS 26 Liquid Glass button capsules,
scroll-edge progressive blur, safe-area status bar insets, and standard title
typography—is rendered by UIKit. Bling configures semantic background tints,
global window tint color, custom `titleView` layouts, and `UIBarButtonItem`
icons. Values verified in code are marked ✓ (match) or ⚠ (mismatch).

| Design Attribute                                              | Figma Design Token                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                          | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                    |
| :------------------------------------------------------------ | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Bar Background (Default / Large Title / Compact)**          | `bling/sys/background/grouped/primary` (`#F1F3F4` light); `Type=Default` overlays a 50%-opacity `Bg` layer of the same token                                                                                                                                                                                                                                                                                                                                                                                                                | `TableViewNavigationController`: `navigationBar.barTintColor = kGroupedPrimaryBackgroundColor` (`#F1F3F4` light / `#202124` dark) ✓<br>`SettingsNavigationController`: `navigationBar.barTintColor = kSecondaryBackgroundColor` (`#F1F3F4` light / `#353739` dark) ⚠ (note: on iOS 15+, `barTintColor` is superseded by `standardAppearance`/`scrollEdgeAppearance` unless set on `UINavigationBarAppearance`)                 |
| **Scrolled Blur Scrim (`Scroll default` / `Scroll compact`)** | Gradient from `bling/sys/background/default/secondary` (`#F1F3F4` @ 90%) to `bling/sys/background/fade/fade-primary` (`#FFFFFF00`), `backdrop-blur: 4px` (plus `blur: 4px` on `Scroll default`)                                                                                                                                                                                                                                                                                                                                             | System-rendered by UIKit (`standardAppearance` / `scrollEdgeAppearance`; progressive edge effect on iOS 26+). `IncognitoInterstitialViewController` manually interpolates `kGroupedPrimaryBackgroundColor` + `kSeparatorColor` alpha on scroll                                                                                                                                                                                 |
| **Bottom Hairline Separator (`Compact`)**                     | `Separator` (`2223:4431`), `1px` (`min-h: 0.5px`), `bling/sys/outline/separator-vibrant` (`#E6E6E6`)                                                                                                                                                                                                                                                                                                                                                                                                                                        | System-rendered by `UINavigationBarAppearance.shadowColor` (hidden at scroll edge by default on iOS 15+ / iOS 26 Liquid Glass); `IncognitoInterstitialViewController` sets `kSeparatorColor` (`#E8EAEC` light / `#474C50` dark) ⚠                                                                                                                                                                                              |
| **Bar Width & Horizontal Padding**                            | `Navigation-bar-iOS` width `375px`; `Navigation-Controls` width `403px`; horizontal inset `bling/shape/spacing/16` (`16px`)                                                                                                                                                                                                                                                                                                                                                                                                                 | Full container/window width; UIKit manages standard `16pt` (compact) / `20pt` (regular width) layout margins ✓                                                                                                                                                                                                                                                                                                                 |
| **Controls Row Height & Total Heights**                       | Controls row `44px`; `Navigation-Controls` heights: `Default title` `54px`, `Chrome logo` `60px`, `Default`/`Default left`/`Default left alternative`/`Compact large` `70px` (with `16px` grabber + `10px` bottom padding), `Large symbols` `137px`, `Large title` `142px`. `Navigation-bar-iOS`: `Compact` `50px`, `Scroll compact` `76px`, `Modal Stack` `102px`, `Scroll default` `170px`, `Default` `177px`, `Large title` `233px`                                                                                                      | Standard UIKit `UINavigationBar`: `44pt` inline (`32pt` compact landscape on iPhone), `96pt` expanded with large title, plus safe-area top inset and optional `UISearchController` row (`~52pt`). Standalone `AutofillAIDatePickerInputView` pins explicit `kNavigationBarHeight`                                                                                                                                              |
| **Inline Title Typography & Color**                           | `Headline/Headline (Semibold)`: `bling/font/font-family/default` (`SF Pro`), `17px`, weight `590` (Semibold), line-height `22px`, tracking `-0.4px`; color `bling/sys/text/primary` (`#000000`)                                                                                                                                                                                                                                                                                                                                             | UIKit system inline title (`UIFontTextStyleHeadline`, 17pt Semibold, Dynamic Type scaled) ✓; `CreatePageInfoNavigationItemTitleView` uses `UIFontTextStyleHeadline` + `kTextPrimaryColor` (`#000000` light / `#FFFFFF` dark) ✓; `BrandedNavigationItemTitleView` (branded init) uses `GetBrandedProductRegularFont(UIFont.labelFontSize)` (`17pt` scaled) in `kGrey700Color` (`#5F6368` light / `#E8EAED` dark) ⚠              |
| **Large Title Typography & Color**                            | `Title/Title Large (Bold)`: `SF Pro`, `34px`, weight `700` (Bold), line-height `41px`, tracking `0.4px`; color `bling/sys/text/primary` (`#000000`)                                                                                                                                                                                                                                                                                                                                                                                         | UIKit system large title (`UIFontTextStyleLargeTitle`, 34pt Bold, Dynamic Type scaled) ✓                                                                                                                                                                                                                                                                                                                                       |
| **Inline Subtitle Typography & Color**                        | `Caption/Caption 1 (Semibold)`: `12/16px`, weight `590`, tracking `0.07px`; `Variant=Default` uses `bling/sys/vibrant/secondary` (`#999999`), whereas `Default left`, `Default left alternative`, and `Large symbols` use `bling/sys/action/level-5` (`#9AA0A6`) ⚠                                                                                                                                                                                                                                                                          | UIKit iOS 26 `navigationItem.subtitle` (system secondary styling, Dynamic Type scaled). Pre-iOS 26 `CreatePageInfoNavigationItemTitleView` uses `UIFontTextStyleFootnote` (`13pt` Regular) in `kTextSecondaryColor` (`#0D0D0F` @ 66% light / `#EBEBF5` @ 60% dark) ⚠                                                                                                                                                           |
| **Large Title Subtitle Typography & Color**                   | `Subhead/Subhead (Semibold)`: `15/20px`, weight `590`, tracking `-0.33px`; color `bling/sys/action/level-5` (`#9AA0A6`)                                                                                                                                                                                                                                                                                                                                                                                                                     | UIKit iOS 26 `navigationItem.largeSubtitle` / `subtitle` (system-rendered); unused with large titles in Bling                                                                                                                                                                                                                                                                                                                  |
| **URL Header Line Typography & Color**                        | Legacy namespace `typography/footnote/regular/*` (`SF Pro Regular`, `13/18px`, tracking `-0.08px`), `bling/sys/text/primary` (`#000000`), padding `8px`                                                                                                                                                                                                                                                                                                                                                                                     | `CreatePageInfoNavigationItemTitleView`: `UIFontTextStyleFootnote` (`13pt` Regular) in `kTextSecondaryColor` (`#0D0D0F` @ 66% light / `#EBEBF5` @ 60% dark), `2pt` gap above title ⚠                                                                                                                                                                                                                                           |
| **Leading & Trailing FAB Button Geometry & Material**         | `44×44px` circle (`bling/shape/corner-radius/fully-rounded` `999px`), gap between sibling buttons `bling/shape/spacing/10` (`10px`), `Elevation/Elevation +13` (`0 4px 12px #1F1F1F1F`). Clear glass: `bling/sys/materials/liquid-glass/light/clear-s` (`#333333` color-dodge + `#F7F7F7`/`#FFFFFF` @ 50%) + `shadow-s`; `Chrome logo` variant uses flat `bling/sys/background/default/opacity` (`#7878801F`) without glass                                                                                                                 | System-rendered by UIKit (on iOS 26+, `UIBarButtonItem` automatically receives circular/capsule Liquid Glass chrome; on iOS 17–18, borderless tinted button with `44×44pt` touch target)                                                                                                                                                                                                                                       |
| **Primary / Prominent Trailing Button Fill & Label**          | `bling/sys/materials/liquid-glass/light/primary-blue` (`#0077FF` + glass tint layers); label/icon binds `bling/macro/FAB/FAB-primary-enabled-label` and `bling/macro/buttons-small/buttons-small-primary-enabled-label`, which resolve to `#00EEFF` (cyan placeholder bug ⚠)                                                                                                                                                                                                                                                                | Global `window.tintColor = kBlueColor` (`#1A73E8` light / `#8AB4F8` dark) set in `appearance_customization.mm` ⚠; iOS 26 `UIBarButtonItemStyleProminent` (used in `CredentialExportViewController`) renders a tinted Liquid Glass capsule using `tintColor` (`kBlueColor`) with system white foreground                                                                                                                        |
| **Text Pill Button (`Buttons-small`)**                        | Padding `13px` vertical / `16px` horizontal (`bling/shape/spacing/13`, `16`), radius `34px` (`999px` on glass fill); `Body/Large (Medium)` (`17/22px`, weight `510`, tracking `-0.41px`); leading label `bling/sys/action/primary-high-inverse` (`#000000`)                                                                                                                                                                                                                                                                                 | System-rendered `UIBarButtonItem` text button (`17pt` Regular/Semibold per `UIBarButtonItemStylePlain` vs `Done`/`Prominent`, tinted by `window.tintColor` / `kBlueColor` pre-iOS 26 or Liquid Glass label color on iOS 26+)                                                                                                                                                                                                   |
| **Bar Button Icon Size & Color**                              | FAB icon: `Symbols/Small (Medium)` (`19/22px`, weight `510`) in `24×24px` box, color `bling/sys/vibrant-controls/quaternary` (`#1C1C1E`). `.base-symbols-toolbar`: `44px` height, `4px` horizontal padding, `12px` icon gap, `36×36px` icon slots; main uses `Title/Title 2 (Regular)` (`22/28px`) (`icon 1` `bling/sys/vibrant-controls/primary` `#404040`, `icon 2`–`5` `bling/ref/color/labels/label-7` `#404040`), while `Variant=Large symbols` overrides to `Symbols/Small (Medium)` (`19px`) in `bling/sys/text/primary` (`#000000`) | Varies across Bling: `SymbolWithConfiguration(symbol, nil)` (UIKit default bar button scale, e.g. `PasswordManagerViewController`), `SymbolWithPointSize(symbol, kSymbolActionPointSize)` (`18pt` Medium, e.g. `PasswordDetailsTableViewController`, `CredentialExportViewController`) ⚠, or `kHelpSymbolSize = 20pt` (`PasswordBreachViewController`) ⚠; system `UIBarButtonSystemItem*` uses UIKit's native SF Symbol sizing |
| **Branded Logo Title Spacing & Sizing**                       | `Variant=Default title` (`rhsIcon=true`): `24×24px` Google Password Manager icon + `bling/shape/spacing/8` (`8px`) gap + `17px` Semibold title. `Variant=Chrome logo`: centered `30×30px` Chrome logo (`1px` padding)                                                                                                                                                                                                                                                                                                                       | `CreatePasswordManagerTitleView`: `17pt` multicolor symbol + `9pt` `titleLogoSpacing` ⚠; `CreateGooglePhotosImageView`: `17pt × 1.75` (`29.75pt`) symbol + `3pt` spacing ⚠; `ShareExtensionSheet`: `29.75pt` multicolor Chromeball + app name                                                                                                                                                                                  |
| **Search Field in Navigation Bar**                            | Pill radius `999px`, `8px` internal padding, `16px` horizontal & bottom outer padding, `19px` Regular `magnifyingglass` (`bling/sys/vibrant/primary` `#333333`), `17/22px` Medium `"Search"` placeholder; `Default`/`Scroll default` use Liquid Glass `Clear` + placeholder `bling/sys/action/level-6` (`#80868B`), whereas `Large title` uses solid `bling/sys/background/default/quaternary` (`#DDE0E1`) + placeholder `bling/sys/text/level-8` (`#7C7E82`)                                                                               | System-rendered `UISearchController` (`UISearchBar` embedded via `navigationItem.searchController`); non-customizable Liquid Glass search pill on iOS 26+ and system grouped search bar on iOS 17–18                                                                                                                                                                                                                           |
| **Sheet Grabber Handle**                                      | `36×5px` pill (`999px` radius) inside `16px`-tall slot (`5px` top padding), `bling/sys/fills/primary` (`#78787833`)                                                                                                                                                                                                                                                                                                                                                                                                                         | System-rendered by `UISheetPresentationController` when `prefersGrabberVisible = YES` (exact system `36×5pt` capsule) ✓                                                                                                                                                                                                                                                                                                        |
| **Modal Stack Scrim & Card Peek**                             | Scrim `bling/macro/navigation-bar/scrim` (`#BCC3CD`); stacked card top `bling/macro/navigation-bar/card-top-container` (`#D4D6D7`), `34px` top corner radius, `17px` horizontal inset                                                                                                                                                                                                                                                                                                                                                       | System-rendered by UIKit modal page-sheet presentation (`UIModalPresentationPageSheet` / `FormSheet`), not controlled by `UINavigationBar`                                                                                                                                                                                                                                                                                     |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. System-rendered UIKit navigation bar chrome vs. full custom Figma tokens

- **Figma**: Models the entire iOS 26 navigation bar stack—including Liquid
  Glass button blurs/fills, progressive scroll-edge blur scrims, status bar
  insets, modal card stacks, and sheet grabbers—using `bling/*` design tokens
  (both Admin Core headers carry `PRODUCTION STATUS: IOS26`).
- **Bling**: Virtually all Top App Bars are native `UINavigationBar` instances
  managed by `UINavigationController` (or subclasses
  `TableViewNavigationController`, `SettingsNavigationController`,
  `BookmarkNavigationController`). UIKit controls bar heights, safe-area insets,
  Liquid Glass button capsules, scroll-edge blur, and back-button transitions
  automatically; Bling cannot style those primitives to match arbitrary Figma
  token values.

### 2. Legacy `barTintColor` / `shadowImage` APIs instead of `UINavigationBarAppearance`

- **Figma**: Assumes modern iOS 26 translucent/Liquid Glass bar transitions
  between top-of-scroll (`Default` / `Large title`) and scrolled
  (`Scroll default` / `Scroll compact`) states.
- **Bling**: Both core shared wrappers (`TableViewNavigationController` and
  `SettingsNavigationController`) still configure
  `self.navigationBar.barTintColor` without creating a
  `UINavigationBarAppearance` object. On iOS 15+, UIKit largely ignores
  `barTintColor` in favor of `standardAppearance` and `scrollEdgeAppearance`,
  and `SettingsNavigationController` sets `kSecondaryBackgroundColor` (`#353739`
  dark) while its view and toolbar use `kGroupedPrimaryBackgroundColor`
  (`#202124` dark). Similarly, `PasswordsInOtherAppsViewController` still uses
  pre-iOS 13 `setBackgroundImage:` and `shadowImage` calls (leaving an unused
  `defaultAppearance` property), whereas only a handful of newer screens
  (`PageActionMenuViewController`, `SetUpListShowMoreViewController`,
  `IncognitoInterstitialViewController`, and pre-iOS 26
  `InfobarModalOverlayCoordinator`) use `UINavigationBarAppearance`.

### 3. Subtitle and URL layouts differ structurally between Figma and Bling

- **Figma**: `Navigation-Controls` supports an inline `Subtitle` below the title
  across five variants, a `Large title` `Subtitle` (`15px`), and a separate
  `URL` row (`13px`) centered *above* the title-and-controls row.
- **Bling**: Native `navigationItem.subtitle` is an iOS 26+ API and is currently
  adopted in only one place (`GeminiWebModalCoordinator`, falling back to
  domain-as-title on pre-iOS 26). Elsewhere (e.g., `PageInfoViewController`),
  Bling uses `CreatePageInfoNavigationItemTitleView`, which stacks the site URL
  *above* the title inside `navigationItem.titleView` using
  `UIFontTextStyleFootnote` (`13pt`) in `kTextSecondaryColor`—not above the
  entire controls row and not below the title.

### 4. Prominent blue Liquid Glass trailing action vs. Bling's standard bar items

- **Figma**: Almost every `Navigation-Controls` variant defaults its trailing
  action (`rhsFab` / `rhsSmallButton`) to a blue-tinted Liquid Glass button
  (`primary-blue` `#0077FF`).
- **Bling**: Global `appearance_customization.mm` tints standard UIKit controls
  with Chrome's `kBlueColor` (`#1A73E8` light / `#8AB4F8` dark), not `#0077FF`.
  Most dismissal/confirmation buttons (`SettingsNavigationController`
  `doneButton`, `cancelButton`, `UIBarButtonSystemItemClose`) rely on default
  system styling; iOS 26 `UIBarButtonItemStyleProminent` is currently used only
  in `CredentialExportViewController`.

### 5. Non-navigation-bar chrome bundled inside `Navigation-bar-iOS` and `Navigation-Controls`

- **Figma**: Embeds the iOS `Status-bar`, modal sheet card stack (`Modal Stack`,
  `cardTopContainer`, `scrim`), sheet `Grabber`, `Search-field`, and a Tab Group
  `Share Bar` inside the navigation bar components.
- **Bling**: UIKit separates these responsibilities across distinct controllers:
  the OS renders the status bar and page-sheet stack,
  `UISheetPresentationController.prefersGrabberVisible` renders the grabber, and
  `navigationItem.searchController` embeds a native `UISearchController`.

### 6. Inconsistent icon sizing and multi-button pill grouping

- **Figma**: Uses `19px` Medium SF Symbols in single FAB buttons, `22px` Regular
  in standalone `.base-symbols-toolbar`, and `19px` Medium when nested in
  `Variant=Large symbols`, grouping up to 5 icons into one Liquid Glass pill.
- **Bling**: Bar button icons are created inconsistently—using default system
  sizing (`SymbolWithConfiguration(symbol, nil)`), `kSymbolActionPointSize`
  (`18pt` Medium), or local constants (`kHelpSymbolSize = 20pt`). Multi-button
  arrays (`rightBarButtonItems` / `leftBarButtonItems`, which UIKit
  automatically groups into Liquid Glass pills on iOS 26+) are rare in Bling
  (`PasswordDetailsTableViewController`, `QRGeneratorViewController`).

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. Missing features and states in Figma

- **Back button & navigation hierarchy**: `Navigation-Controls` renders generic
  `plus` icons in `lhsFab` and does not model the native iOS Back chevron (with
  or without previous-screen title).
- **Disabled & menu-triggered bar buttons**: `Navigation-Controls` does not
  expose disabled button states (even though `.base.fab-button-icon` defines
  `State=Disabled` and Bling disables `UIBarButtonItem`s during editing or
  incomplete forms) or menu-bearing bar buttons (`initWithImage:menu:`).
- **Standard `Compact large` mismatch**: `Navigation-Controls` defines
  `Variant=Compact large` (a `34px` Bold large title inline on the same `44px`
  row as trailing buttons), which has no direct native `UINavigationBar`
  equivalent in UIKit.
- **Dark standalone bar (`UIBarStyleBlack`)**: Used in
  `InactiveTabsViewController` over a black tab grid, not modeled as a
  high-contrast/inverted bar variant in Figma.
- **Dynamic Type clamping**: Some Bling modal navigation bars clamp
  `minimumContentSizeCategory` / `maximumContentSizeCategory` (e.g.,
  `AccountPickerConfirmationScreenViewController`,
  `ConsistencyDefaultAccountViewController` clamp to `Large`–`XXL`); Figma
  models only default `Large` text size.

### 2. Token hygiene bugs, placeholders, and legacy namespaces in Figma

- **Broken cyan `#00EEFF` macro token**: Both
  `bling/macro/FAB/FAB-primary-enabled-label` and
  `bling/macro/buttons-small/buttons-small-primary-enabled-label` resolve to
  `#00EEFF` (bright cyan) in the Figma file instead of white (`#FFFFFF`) on the
  primary-blue Liquid Glass button.
- **Inconsistent icon color token in `.base-symbols-toolbar`**: `icon 1` binds
  semantic `bling/sys/vibrant-controls/primary` (`#404040`), while `icon 2`
  through `icon 5` bind reference token `bling/ref/color/labels/label-7`
  (`#404040`). In addition, `.base-symbols-toolbar`'s inner `Liquid-glass-s`
  layer uses `bling/shape/corner-radius/10` inside a `corner-radius/34` outer
  frame.
- **Inconsistent subtitle tokens across `Navigation-Controls`**:
  `Variant=Default` binds `bling/sys/vibrant/secondary` (`#999999`), whereas
  `Default left`, `Default left alternative`, `Large title`, and `Large symbols`
  bind `bling/sys/action/level-5` (`#9AA0A6`). `Large title` uses `Subhead`
  (`15px`), while `Large symbols` uses `Caption 1` (`12px`) under the same
  `34px` large title.
- **Inconsistent search-field styling inside `Navigation-bar-iOS`**:
  `Type=Default` and `Type=Scroll default` style the embedded `Search-field`
  with Liquid Glass `Clear` and `bling/sys/action/level-6` (`#80868B`)
  placeholder text, whereas `Type=Large title` uses a solid opaque fill
  (`bling/sys/background/default/quaternary`, `#DDE0E1`) and
  `bling/sys/text/level-8` (`#7C7E82`).
- **Legacy token namespaces**: The `URL` slot in `Navigation-Controls`
  (`Default`, `Chrome logo`) binds legacy `typography/footnote/regular/*` tokens
  instead of `bling/font/*`; the optional `Share Bar` in `Type=Scroll default`
  binds pre-iOS 26 `bling/ref/color/materials/regular/dark-0-41%`.
- **Width mismatch & redundant `Mode` axis**: `Navigation-bar-iOS` main variants
  are `375px` wide, while `Navigation-Controls` main variants are `403px` wide.
  `.base.fab-button-icon` exposes a redundant `Mode` (`Light` | `Dark`) variant
  axis alongside variable modes, and its `Tinted=True` matrix omits
  `Destructive`, `Destructive-tinted`, and `Tertiary` states.
- **Unfinished Figma guidance frame**: In `Guidance/Navigation-bar`
  (`2878:6393`), the hidden `Do's-Don'ts` section (`25372:32045`) contains
  `"TBD"` placeholder copy.

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- **Orient users clearly within a hierarchy**: Place a navigation bar at the top
  of screens and modal sheets that belong to a multi-level flow or need
  persistent screen-level actions. Keep titles concise—around 15 characters or
  fewer—so the title does not collide with or truncate beside the back control
  and trailing actions.
- **Use Large Titles for top-level hubs and Inline Titles for detail views**:
  Use a large title on primary entry screens (such as top-level Settings,
  Bookmarks, History, or Downloads) so users immediately recognize where they
  are, and allow it to collapse smoothly into an inline title on scroll. Use
  inline titles on pushed child screens and compact modal sheets to preserve
  vertical space for content.
- **Keep bar actions minimal and predictable**: Place navigation or dismissal
  controls on the leading edge (such as Back or Cancel) and primary confirmation
  or screen-level actions on the trailing edge (such as Done, Close, or Edit).
  Avoid crowding multiple buttons on both edges—especially when displaying a
  title—and group related secondary icon actions cleanly only when all are
  essential.
- **Use subtitles and URL prompts sparingly**: Add a subtitle or host URL only
  when secondary context (such as the current website origin or account scope)
  is critical to interpreting the screen's controls. Avoid wrapping multi-line
  subtitles inside the navigation bar.
- **Embrace native platform chrome and scroll transitions**: Let the operating
  system render the navigation bar surface, scroll-edge blur, sheet grabber, and
  button capsules rather than drawing custom bars or static dividers that
  conflict with system translucency and modal sheet presentation.
- **Attach search directly to searchable lists**: When a list screen supports
  filtering (such as Bookmarks, Passwords, Downloads, or Languages), integrate
  the search field directly with the navigation bar so scrolling, cancellation,
  and focus transitions follow familiar iOS conventions.

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **Reuse Bling navigation controllers and native `UINavigationBar`**: Wrap
  table-based modals in `TableViewNavigationController` and settings flows in
  `SettingsNavigationController` rather than manually laying out standalone
  `UINavigationBar` views. Prefer `UINavigationBarAppearance`
  (`standardAppearance`, `scrollEdgeAppearance`, `compactAppearance`) over
  deprecated `barTintColor` / `shadowImage` / `setBackgroundImage:` APIs, and
  avoid forcing opaque backgrounds on iOS 26+ (following the
  `if (!@available(iOS 26, *))` pattern in `InfobarModalOverlayCoordinator`) so
  Liquid Glass edge effects render natively.
- **VoiceOver semantics & labels**: UIKit automatically marks standard
  `UINavigationBar` titles as headers and exposes system `UIBarButtonItem`
  labels. Any custom `navigationItem.titleView` must set
  `isAccessibilityElement = YES` (or configure child labels) and include
  `UIAccessibilityTraitHeader` (as done in `BrandedNavigationItemTitleView`).
  Every icon-only `UIBarButtonItem` must set a localized `accessibilityLabel`
  and stable `accessibilityIdentifier` (e.g., `kSettingsDoneButtonId`).
- **Dynamic Type & Display Accommodations**: Native `UINavigationBar` titles,
  subtitles, and bar button items scale automatically with Dynamic Type and
  respect **Reduce Transparency**, **Increase Contrast**, and **Button Shapes**
  (and show Large Content Viewer previews on long press for bar buttons). Custom
  `titleView` labels (`BrandedNavigationItemTitleView`,
  `CreatePageInfoNavigationItemTitleView`) must enable
  `adjustsFontForContentSizeCategory = YES` and use `UIFontMetrics`-scaled fonts
  with semantic colors (`kTextPrimaryColor`, `kTextSecondaryColor`). Only clamp
  `minimumContentSizeCategory` / `maximumContentSizeCategory` when strictly
  required to prevent clipping in compact modal sheets.
- **Hardware keyboard & iPadOS pointer support**: Modal navigation controllers
  should support Escape-to-dismiss via `UIKeyCommand.cr_close` (implemented in
  `SettingsNavigationController` with `canBecomeFirstResponder = YES`, guarded
  when a child modal is presented). Native `UIBarButtonItem` controls
  automatically provide iPadOS pointer lift/hover effects and standard 44×44pt
  minimum touch targets.

### 3. Icon Usage Guidelines

- **Prefer system `UIBarButtonSystemItem` for standard actions**: Use
  `UIBarButtonSystemItemClose`, `UIBarButtonSystemItemDone`,
  `UIBarButtonSystemItemCancel`, `UIBarButtonSystemItemAdd`, and
  `UIBarButtonSystemItemTrash` so UIKit automatically applies localized labels,
  iOS 26 Liquid Glass styling, and appropriate system symbols (e.g., checkmark /
  `xmark` capsules on iOS 26+).
- **Use default UIKit sizing or `kSymbolActionPointSize` for custom icon bar
  buttons**: Pass monochrome SF Symbols or template custom symbols via
  `SymbolWithConfiguration(symbol, nil)` (letting UIKit pick the native bar
  symbol metrics) or `SymbolWithPointSize(symbol, kSymbolActionPointSize)`
  (`18pt` Medium) so icons tint cleanly with `window.tintColor` (`kBlueColor`),
  destructive `kRedColor`, disabled dimming, and Liquid Glass vibrancy.
- **Reserve multicolor assets for branded title views**: Use
  `BrandedNavigationItemTitleView` with `MakeSymbolMulticolor(...)` (such as
  `CreatePasswordManagerTitleView` or `ShareExtensionSheet`) only for product
  branding in `navigationItem.titleView`, never for interactive action buttons.
