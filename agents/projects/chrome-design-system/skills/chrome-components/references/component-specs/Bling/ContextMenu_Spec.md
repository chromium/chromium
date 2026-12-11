# Context Menu Spec (Bling)

This document maps the specifications of the **Context Menu** (Bling) component
across Figma and code.

______________________________________________________________________

## Overview

The **Context Menu** is a transient, system-rendered floating menu triggered by
a long press, secondary click, or menu-enabled button tap to expose contextual
actions for a selected element or web content, modeled in Figma with iOS 26
Liquid Glass styling and sub-components for items, item groups, quick actions,
URL headers, and section titles. On iOS (Bling), Chrome delegates menu rendering
to native UIKit menus (`UIContextMenuInteraction`, `UIContextMenuConfiguration`,
`UIMenu`, and `UIAction`), built through shared Bling factories
(`ActionFactory`, `BrowserActionFactory`) and web content providers
(`ContextMenuConfigurationProvider`).

______________________________________________________________________

## 1. Component Metadata & Source Files

| Feature            | Figma Component                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                | Bling (iOS)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                          |
| :----------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Component Name** | `Context-menu`<br>`.base.context-menu-item`<br>`.base.item-list`<br>`.base.quick-actions`<br>`.base.context.menu.quick-action`<br>`.base.image-link`<br>`.base.section-title`                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                  | `UIContextMenuInteraction`<br>`UIContextMenuConfiguration`<br>`UIMenu`<br>`UIAction`<br>`ActionFactory`<br>`BrowserActionFactory`<br>`ContextMenuConfigurationProvider`                                                                                                                                                                                                                                                                                                                                                                                                                                                              |
| **Source Files**   | [Figma Link: `Context-menu` (`2245:6731`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2245-6731&m=dev)<br>[Figma Link: `.base.context-menu-item` (`2237:4673`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2237-4673&m=dev)<br>[Figma Link: `.base.item-list` (`2228:3804`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2228-3804&m=dev)<br>[Figma Link: `.base.quick-actions` (`19830:45758`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=19830-45758&m=dev)<br>[Figma Link: `.base.context.menu.quick-action` (`19866:82025`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=19866-82025&m=dev)<br>[Figma Link: `.base.image-link` (`19873:89898`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=19873-89898&m=dev)<br>[Figma Link: `.base.section-title` (`20549:55293`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=20549-55293&m=dev) | UIKit (`UIContextMenuInteraction`, `UIContextMenuConfiguration`, `UIMenu`, `UIAction`) — [Apple UIKit Context Menus](https://developer.apple.com/documentation/uikit/uicontextmenuinteraction)<br>[ios/chrome/browser/menu/ui_bundled/action_factory.h](//src/ios/chrome/browser/menu/ui_bundled/action_factory.h)<br>[ios/chrome/browser/menu/ui_bundled/browser_action_factory.h](//src/ios/chrome/browser/menu/ui_bundled/browser_action_factory.h)<br>[ios/chrome/browser/context_menu/ui_bundled/context_menu_configuration_provider.h](//src/ios/chrome/browser/context_menu/ui_bundled/context_menu_configuration_provider.h) |

> Source page:
> [Context-menu (`2228:5542`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=2228-5542)
> (contains showcase frame `Core-components/Context-menu` `2278:12410` and
> `🚧 Guidance/Context-menu` `3388:26541`). Main components live in the Admin
> Core container
> [Context Menu (`4095:14787`)](https://www.figma.com/design/NneDzRUl2m5Q1meE24ehqq/Chrome-iOS--Bling--Design-Kit?node-id=4095-14787&m=dev).
>
> Related Bling helpers & callers:
> [action_factory.mm](//src/ios/chrome/browser/menu/ui_bundled/action_factory.mm),
> [browser_action_factory.mm](//src/ios/chrome/browser/menu/ui_bundled/browser_action_factory.mm),
> [context_menu_configuration_provider.mm](//src/ios/chrome/browser/context_menu/ui_bundled/context_menu_configuration_provider.mm),
> [context_menu_utils.mm](//src/ios/chrome/browser/context_menu/ui_bundled/context_menu_utils.mm),
> [image_preview_view_controller.mm](//src/ios/chrome/browser/context_menu/ui_bundled/image_preview_view_controller.mm),
> [link_preview_view_controller.mm](//src/ios/chrome/browser/context_menu/ui_bundled/link_preview/link_preview_view_controller.mm),
> [toolbar_button_menu_factory.mm](//src/ios/chrome/browser/toolbar/ui/buttons/toolbar_button_menu_factory.mm),
> [tab_context_menu_helper.mm](//src/ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_context_menu/tab_context_menu_helper.mm),
> [composebox_menu_context_menu_builder.mm](//src/ios/chrome/browser/composebox/menu/ui/composebox_menu_context_menu_builder.mm),
> [symbol_configurations.mm](//src/ios/chrome/browser/shared/ui/symbols/symbol_configurations.mm),
> and
> [symbol_helpers.mm](//src/ios/chrome/browser/shared/ui/symbols/symbol_helpers.mm).

______________________________________________________________________

## 2. Variants & Properties

Figma variant axes:

- **`Context-menu`** (`2245:6731`, standalone component): no variant axes;
  boolean properties `Image link` (default `false`) × `Quick actions` (default
  `false`) × `Item group 2` (default `false`) × `Item group 3` (default
  `false`). `item-list 1` is always shown.
- **`.base.context-menu-item`** (`2237:4673`, component set): `Mode` (`Light` |
  `Dark`) × `Type` (`Default` | `Disable` | `Destructive`), plus component
  properties `Label` (text, default `"Label"`), `Sublabel` (boolean, default
  `false`), `Leading icon` (instance swap, default `square.dashed`),
  `Trailing icon` (boolean, default `true`), and `arrow indicator` (instance
  swap, default `chevron.forward`). Note: the `Mode` axis is redundant with
  Figma variable modes and should ideally be removed, though it is currently
  used here to toggle Figma blend modes (`plus-lighter` / `color-dodge`) for
  Liquid Glass vibrancy.
- **`.base.item-list`** (`2228:3804`, standalone component): no variant axes;
  boolean properties `Top Separator` (default `false`) × `Section title`
  (default `false`) × `Item 1`…`Item 10` (all default `true`) ×
  `Bottom Separator` (default `false`).
- **`.base.quick-actions`** (`19830:45758`, standalone component): no variant
  axes; boolean properties `Action 1` (default `true`) × `Action 2` (default
  `true`) × `Action 3` (default `true`) × `Separator` (default `true`).
- **`.base.context.menu.quick-action`** (`19866:82025`, component set): `Mode`
  (`Light` | `Dark`) × `Destructive` (`False` | `True`), plus `Selected`
  (boolean, default `false`), `Text` (text, default `"Label"`), and `Instance`
  (instance swap, default `square.dashed`). `Mode` is redundant with variable
  modes (currently used to toggle dark blend mode and hardcoded selection fill).
- **`.base.image-link`** (`19873:89898`, component set): `Mode` (`Light` |
  `Dark`), plus `Link` (text). `Mode` is redundant with variable modes
  (currently used to apply `plus-lighter` in Dark).
- **`.base.section-title`** (`20549:55293`, component set): `Mode` (`Light` |
  `Dark`), plus `Text` (text, default `"Section Title"`). `Mode` is redundant
  with variable modes (currently switches between `text/tertiary` and
  `text/secondary` + `plus-lighter`).

| Feature / Variant                   | Figma Component                                                                                                                                                      | Bling (iOS)                                                                                                                                                                                                                                       |
| :---------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| **Default menu item**               | `.base.context-menu-item` (`Type=Default`)                                                                                                                           | `UIAction` (`[ActionFactory actionWithTitle:image:type:block:]`) with default `attributes = 0`                                                                                                                                                    |
| **Destructive item**                | `.base.context-menu-item` (`Type=Destructive`)                                                                                                                       | `UIAction` with `attributes = UIMenuElementAttributesDestructive` (e.g., `actionToDeleteWithBlock:`, `actionToCloseCurrentTab`)                                                                                                                   |
| **Disabled item**                   | `.base.context-menu-item` (`Type=Disable`)                                                                                                                           | `UIAction` with `attributes \|= UIMenuElementAttributesDisabled` (e.g., policy-blocked `Save Image`, quota-exhausted Gemini, disabled Incognito)                                                                                                  |
| **Item subtitle / sublabel**        | `.base.context-menu-item` (`Sublabel=true`)                                                                                                                          | `UIAction.subtitle` (e.g., `"Blocked by your organization"` in `ContextMenuConfigurationProvider`, primary account email in `AccountMenuViewController`, item subtitles in `ComposeboxMenuContextMenuBuilder`)                                    |
| **Item icon**                       | `.base.context-menu-item` (`Leading icon` instance swap, always present)                                                                                             | `UIAction.image` / `UIMenu.image`, built via `SymbolWithPointSize(symbol, kSymbolActionPointSize)` (optional; `nil` allowed, e.g., Drive sort/identity actions). Rendered leading on iOS 26+, trailing on iOS 17–18                               |
| **Submenu (collapsed / expanded)**  | `.base.context-menu-item` (`Trailing icon=true`, `arrow indicator=chevron.forward`); expanded state mocked on showcase page by stacking two `Context-menu` instances | Nested `UIMenu` without `UIMenuOptionsDisplayInline` (e.g., `menuToAddTabToGroupWithGroups:`, `menuToMoveTabToGroupWithGroups:`, `menuToOpenLinkInGroupWithGroups:`, `saveImageInMenu`). UIKit draws the chevron and expands the submenu natively |
| **Inline item group & separator**   | `Context-menu` (`Item group 2`, `Item group 3`) + `.base.item-list` (`Top Separator` / `Bottom Separator`)                                                           | Inline `UIMenu` with `options:UIMenuOptionsDisplayInline` (e.g., `linkOpeningMenu`, `imageOpeningMenu`, `TabContextMenuHelper`, `ToolbarButtonMenuFactory`)                                                                                       |
| **Section title**                   | `.base.item-list` (`Section title=true`) → `.base.section-title`                                                                                                     | Non-empty `title` on an inline `UIMenu` (`options:UIMenuOptionsDisplayInline`), e.g., `ComposeboxMenuContextMenuBuilder`                                                                                                                          |
| **URL / title header**              | `Context-menu` (`Image link=true`) → `.base.image-link`                                                                                                              | Top-level `[UIMenu menuWithTitle:menuTitle children:menuElements]` in `ContextMenuConfigurationProvider`, formatted by `GetContextMenuTitle(params)` (truncated at 100 chars with `"…"`)                                                          |
| **Quick actions row**               | `Context-menu` (`Quick actions=true`) → `.base.quick-actions` + up to 3 `.base.context.menu.quick-action` (`Destructive=False\|True`, `Selected=false\|true`)        | Supported by UIKit via `UIMenu.preferredElementSize = UIMenuElementSizeSmall` / `UIMenuElementSizeMedium` (iOS 16+), but **not used anywhere in Bling**                                                                                           |
| **Single-selection checkmark**      | *(Not modeled in Figma)*                                                                                                                                             | `UIAction.state = UIMenuElementStateOn` inside a `UIMenu` with `options:UIMenuOptionsSingleSelection` (e.g., current Tab Group and Drive identity in `ActionFactory`, `AppBarAssistantButtonMenuFactory`, `ComposeboxMenuContextMenuBuilder`)     |
| **Hidden item**                     | *(Not modeled in Figma)*                                                                                                                                             | `UIAction.attributes \|= UIMenuElementAttributesHidden` (used in `ComposeboxInputPlateViewController`)                                                                                                                                            |
| **Deferred / async menu items**     | *(Not modeled in Figma)*                                                                                                                                             | `UIDeferredMenuElement` (e.g., `ToolbarButtonMenuFactory` `deferredMenuForNewTabButton` for clipboard actions)                                                                                                                                    |
| **Rich content / targeted preview** | *(Not modeled in Figma — text URL header only)*                                                                                                                      | `UIContextMenuConfiguration` `previewProvider` (`ImagePreviewViewController` for standalone web images, WebKit default preview for web links, `LinkPreviewCoordinator` on NTP) and `UITargetedPreview` for native UI triggers                     |
| **Multi-window activation action**  | *(Not modeled in Figma)*                                                                                                                                             | `UIWindowSceneActivationAction` (`BrowserActionFactory` `actionToOpenInNewWindowWithActivity:`)                                                                                                                                                   |
| **Trigger mechanism**               | *(Static container)*                                                                                                                                                 | Long press via `UIContextMenuInteraction` / `WKWebView` / `UITableViewDelegate` / `UICollectionViewDelegate`, or single tap via `UIButton.showsMenuAsPrimaryAction = YES`                                                                         |

______________________________________________________________________

## 3. Design Token Comparison (Side-by-Side)

Native `UIMenu` / `UIAction` appearance is rendered by UIKit (iOS 26 Liquid
Glass material, vibrancy, layout, shadows, typography, and separators) and
cannot be customized by Bling beyond menu structure, text, images, attributes,
and preview view controllers. Values verified in code are marked ✓ (match) or ⚠
(mismatch).

| Design Attribute                                                                  | Figma Design Token                                                                                                                                                                                                                                                                                                                                                                                                                                                                              | Bling (iOS)                                                                                                                                                                                                                                                                                                     |
| :-------------------------------------------------------------------------------- | :---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Menu Container Surface / Material**                                             | `Glass` → `Liquid-glass-m`: `bling/sys/materials/liquid-glass/light/regular` (`#262626` color-dodge + `#f5f5f599`), `Glass/Regular/Light` (`Effect(type: GLASS, radius: 20)`), plus `Tint` (`bling/sys/background/default/primary` `#ffffff` @ 30% opacity)                                                                                                                                                                                                                                     | System-rendered by UIKit (iOS 26 Liquid Glass material / pre-iOS 26 system blur material; non-customizable)                                                                                                                                                                                                     |
| **Menu Corner Radius**                                                            | `bling/shape/corner-radius/34` (`34px`) on `Tint` & `Glass/Clear` (outer `Glass` wrapper has `bling/shape/corner-radius/10`; `.base.item-list` uses `Scale/Radius/12` / `bling/shape/corner-radius/12`)                                                                                                                                                                                                                                                                                         | System-rendered by UIKit (adaptive Liquid Glass corner radius on iOS 26+; non-customizable)                                                                                                                                                                                                                     |
| **Menu Shadow**                                                                   | `bling/sys/materials/liquid-glass/light/shadow-m` (`#000000`, `blur 20px`, `backdrop-blur 40px`, `bg #00000014`, `mix-blend-hard-light`)                                                                                                                                                                                                                                                                                                                                                        | System-rendered by UIKit (non-customizable)                                                                                                                                                                                                                                                                     |
| **Menu Width**                                                                    | Default `300px`, `min-width: 238px` (`Context-menu`); standalone `.base.item-list` / `.base.context-menu-item` main width `343px`                                                                                                                                                                                                                                                                                                                                                               | System-determined by UIKit based on `preferredElementSize`, content, and Dynamic Type                                                                                                                                                                                                                           |
| **Menu Vertical Padding**                                                         | `bling/shape/spacing/10` (`10px`) top & bottom on `Context-menu`                                                                                                                                                                                                                                                                                                                                                                                                                                | System-rendered by UIKit                                                                                                                                                                                                                                                                                        |
| **Item Group Horizontal Padding**                                                 | `bling/shape/spacing/16` (`16px`) inside `Context-menu` (`Scale/4x Scale/16` on standalone `.base.item-list`)                                                                                                                                                                                                                                                                                                                                                                                   | System-rendered by UIKit                                                                                                                                                                                                                                                                                        |
| **Item Row Padding & Height**                                                     | Horizontal `bling/shape/spacing/8` (`8px`), vertical `bling/shape/spacing/10` (`10px`), icon-to-label gap `bling/shape/spacing/8` (`8px`), single-line height `42px`                                                                                                                                                                                                                                                                                                                            | System-rendered by UIKit (scales automatically with Dynamic Type)                                                                                                                                                                                                                                               |
| **Item Label Typography**                                                         | `Body/Large (Regular)`: `bling/font/font-family/default` (`SF Pro`), `bling/font/font-size/body/body-large` (`17px`), `bling/font/font-weight/regular` (`400`), `bling/font/line-height/body/body-large` (`22px`), `bling/font/letter-spacing/body/body-large-wide` (`-0.43px`)                                                                                                                                                                                                                 | System-rendered by UIKit (`UIFontTextStyleBody`, 17pt Regular default, Dynamic Type scaled) ✓                                                                                                                                                                                                                   |
| **Item Label Color (Default)**                                                    | `bling/sys/vibrant/primary` (`#333333` light; `#ffffff` + `mix-blend-plus-lighter` dark)                                                                                                                                                                                                                                                                                                                                                                                                        | System-rendered UIKit vibrant primary label color                                                                                                                                                                                                                                                               |
| **Item Label Color (Disabled)**                                                   | `bling/sys/vibrant/quaternary` (`#d9d9d9`)                                                                                                                                                                                                                                                                                                                                                                                                                                                      | System-rendered UIKit disabled label color via `UIMenuElementAttributesDisabled`                                                                                                                                                                                                                                |
| **Item Label Color (Destructive)**                                                | `bling/ref/color/iOS/red-2` (`#ff4245`) *(reference token, not semantic)*                                                                                                                                                                                                                                                                                                                                                                                                                       | System-rendered UIKit destructive red (`systemRed`) via `UIMenuElementAttributesDestructive`                                                                                                                                                                                                                    |
| **Item Sublabel Typography & Color**                                              | `bling/font/font-size/subhead/subhead` (`15px`), `bling/font/line-height/subhead/subhead` (`20px`), `bling/font/letter-spacing/subhead/subhead` (`-0.33px`), Regular (`400`); color hardcoded `#78787a` *(no variable bound)*                                                                                                                                                                                                                                                                   | System-rendered UIKit `UIAction.subtitle` secondary vibrant styling (Dynamic Type scaled)                                                                                                                                                                                                                       |
| **Leading Action Icon**                                                           | `Symbols/Small (Medium)`: `bling/font/font-size/symbols/symbols-small` (`19px`), `bling/font/font-weight/medium` (`510`), `bling/font/line-height/symbols/symbols-small` (`22px`), in `24×22px` box; color matches row label                                                                                                                                                                                                                                                                    | `SymbolWithPointSize(symbol, kSymbolActionPointSize)`: `kSymbolActionPointSize = 18` pt ⚠, `UIImageSymbolWeightMedium`, `UIImageSymbolScaleMedium` (`symbol_configurations.mm` / `symbol_helpers.mm`); tinted automatically by UIKit unless `UIImageRenderingModeAlwaysOriginal` / multicolor is explicitly set |
| **Submenu Indicator Chevron**                                                     | `Symbols/Extra Small (Semibold)`: `bling/font/font-size/symbols/symbols-extra-small` (`14px`), `bling/font/font-weight/semibold` (`590`), `chevron.forward` / `chevron.right` in `16×18px` box; color matches row label                                                                                                                                                                                                                                                                         | System-rendered by UIKit for nested `UIMenu` items                                                                                                                                                                                                                                                              |
| **Group Separator**                                                               | `Separator` (`2223:4431`): `1px` line in `21px`-tall container, color `bling/sys/outline/separator-vibrant` (`#e6e6e6`), inset `8px` inside `.base.item-list` (`24px` from menu edge) and `16px` inside `.base.quick-actions` (`26px` from menu edge)                                                                                                                                                                                                                                           | System-rendered by UIKit between `UIMenuOptionsDisplayInline` sections                                                                                                                                                                                                                                          |
| **Section Title**                                                                 | `Footnote/Footnote (Medium)`: `13/18px`, weight `510`, tracking `-0.08px`; Light `bling/sys/text/tertiary` (`#3c3c4399`) @ 90% opacity, Dark `bling/sys/text/secondary` (`#ebebf599`) + `plus-lighter`; padding `4px 8px 10px 8px`                                                                                                                                                                                                                                                              | System-rendered by UIKit for non-empty `title` on `UIMenuOptionsDisplayInline`                                                                                                                                                                                                                                  |
| **URL Header (`.base.image-link`)**                                               | `Caption/Caption 1 (Regular)`: `12/16px`, weight `400`, tracking `0.07px`, `bling/sys/text/tertiary` (`#3c3c4399`); padding `16px 28px`                                                                                                                                                                                                                                                                                                                                                         | System-rendered by UIKit for top-level `UIMenu.title` (text populated via `GetContextMenuTitle(params)`)                                                                                                                                                                                                        |
| **Quick Action Tile (`.base.quick-actions` / `.base.context.menu.quick-action`)** | Row `px: 10px`, `gap: 6px`; tile `h: 54px`, `w: 70px` (flex-1), `px: 4px`, `py: 6px`, `gap: 4px`, `bling/shape/corner-radius/20` (`20px`); icon `16px` (`Typography/Symbol/Small-medium/Family` Regular, `24×24` in `h: 20px`); label hardcoded `SF Pro Medium 12/18`; Default color `bling/ref/color/labels/label-7` (`#404040` light) / `bling/sys/text/white` (dark), Destructive `bling/ref/color/iOS/red-2`; `Selected=true` hardcoded `#ededed` (light) / `#121212` `plus-lighter` (dark) | *(Not used in Bling — UIKit renders small/medium element rows when `preferredElementSize` is set)*                                                                                                                                                                                                              |
| **Image Preview Loading / Error Surface (Code-only)**                             | *(Not modeled in Figma)*                                                                                                                                                                                                                                                                                                                                                                                                                                                                        | `ImagePreviewViewController`: `kWhiteBlackAlpha50Color` overlay, `kTextSecondaryColor` spinner / `17pt` `SymbolPhoto` error icon, initial `preferredContentSize = 40×40pt`                                                                                                                                      |
| **Link Preview Header (Code-only, NTP)**                                          | *(Not modeled in Figma)*                                                                                                                                                                                                                                                                                                                                                                                                                                                                        | `LinkPreviewViewController`: `kBackgroundColor` URL bar (`13pt` vertical / `16pt` horizontal padding), `UIFontTextStyleFootnote` in `kTextSecondaryColor`, `kSeparatorColor` hairline                                                                                                                           |

______________________________________________________________________

## 4. Architectural & Implementation Gaps

### 1. System-rendered UIKit chrome cannot be styled to match custom Figma tokens

- **Figma**: Models the full iOS 26 Liquid Glass container, vibrancy blend
  modes, radii (`34px`), paddings, typography, and separator geometry using
  `bling/*` tokens.
- **Bling**: All context menus are native `UIMenu` / `UIAction` hierarchies
  rendered by UIKit. Bling cannot customize the menu container's background
  material, corner radius, shadow, row padding, typography, text colors, or
  separator appearance. Any token drift between Figma and the OS is a Figma kit
  maintenance issue rather than a code bug.
- **OS version split**: Figma models the **iOS 26** Liquid Glass layout with
  **leading** icons (labeled `PRODUCTION STATUS: IOS26` on the Admin Core
  header). On iOS 17–18, UIKit renders the same `UIAction.image` on the
  **trailing** edge in a pre-Liquid Glass blur surface; on iOS 26+, UIKit
  automatically adopts the Liquid Glass container and leading icon layout
  without Bling code changes.

### 2. Quick Actions row modeled in Figma is unused in Bling

- **Figma**: `Context-menu` exposes a `Quick actions` toggle composing
  `.base.quick-actions` and up to three `.base.context.menu.quick-action` tiles
  (icon above short label, optional destructive styling, and a `Selected`
  state).
- **Bling**: UIKit supports horizontal quick-action rows via
  `UIMenu.preferredElementSize = UIMenuElementSizeSmall` (or
  `UIMenuElementSizeMedium`), but `preferredElementSize` is not set anywhere in
  `ios/chrome/`. Every Bling context menu uses default vertical list rows.

### 3. Rich content previews vs. text-only URL header

- **Figma**: Models only `.base.image-link`, a caption-styled URL string at the
  top of the menu container.
- **Bling**: `ContextMenuConfigurationProvider` combines a top-level
  `UIMenu.title` (derived from link URL, image URL, title attribute, or alt text
  via `GetContextMenuTitle(params)`, truncated at 100 characters with `"…"`,
  plus an internal tap hook to open a full-URL `UIAlertController`) with
  `UIContextMenuConfiguration`'s `previewProvider`:
  - Standalone web images render `ImagePreviewViewController` (async fetch,
    sandboxed `JavaScriptImageTranscoder`, downsampled preview, 1-second delayed
    spinner, and fallback error placeholder).
  - Web links rely on WebKit's native link preview; New Tab Page items can
    present `LinkPreviewCoordinator` / `LinkPreviewViewController`.
  - Native UI triggers (Tab Grid cells, Location Bar, Most Visited tiles, App
    Bar buttons) supply custom `UITargetedPreview` lift animations.

### 4. Action symbol point size discrepancy and custom icon rendering

- **Figma**: `.base.context-menu-item` sizes leading symbols at `19px`
  (`bling/font/font-size/symbols/symbols-small`, weight `510` / Medium) inside a
  `24×22px` frame.
- **Bling**: `ActionFactory` and `BrowserActionFactory` create action icons with
  `SymbolWithPointSize(symbol, kSymbolActionPointSize)`, where
  `kSymbolActionPointSize = 18` pt (`UIImageSymbolWeightMedium`,
  `UIImageSymbolScaleMedium`). In addition, several Bling actions pass
  non-monochrome `UIImage` assets not represented in Figma: tinted
  `SymbolCircleFill` dots (`UIImageRenderingModeAlwaysOriginal`) for Tab Groups,
  `MakeSymbolMulticolor` for `SymbolMoveFolder`, and a custom-rendered emoji
  image for the Gemini image-context-menu entry point.

### 5. Dynamic, deferred, and specialized UIKit elements vs. fixed Figma slots

- **Figma**: `Context-menu` hard-caps inline groups at three (`item-list 1`–`3`)
  and `.base.item-list` hard-caps each group at 10 items.
- **Bling**: Menus are built dynamically from runtime state, enterprise policies
  (`DataControlsTabHelper`, `kDownloadRestrictions`), and profile capabilities.
  Code also uses UIKit element types absent from Figma, including
  `UIDeferredMenuElement` (async clipboard menu items in
  `ToolbarButtonMenuFactory`) and `UIWindowSceneActivationAction` ("Open in New
  Window" in `BrowserActionFactory`).

### 6. Section titles are rarely used in Bling

- **Figma**: `.base.item-list` includes a `Section title` toggle backed by
  `.base.section-title`.
- **Bling**: Nearly all inline `UIMenu` groups (`UIMenuOptionsDisplayInline`)
  pass an empty title `@""` so UIKit draws only a separator. Only
  `ComposeboxMenuContextMenuBuilder` currently sets non-empty titles on inline
  sections.

______________________________________________________________________

## 5. Styling, Variants, Features and States Mismatches

### 1. Missing states and features in Figma

- **Single-selection checkmark (`UIMenuElementStateOn`)**: Used with
  `UIMenuOptionsSingleSelection` in `ActionFactory` (current Tab Group and Drive
  identity selection), `AppBarAssistantButtonMenuFactory`, and
  `ComposeboxMenuContextMenuBuilder`, but `.base.context-menu-item` has no
  selected/checked state.
- **Pressed / highlighted row state**: `.base.context-menu-item` has no pressed
  or highlighted state (only `.base.context.menu.quick-action` has a `Selected`
  boolean).
- **Icon-less items**: `.base.context-menu-item` exposes `Leading icon` only as
  an instance swap with no boolean visibility toggle, even though Bling creates
  text-only `UIAction` items (`image:nil`, e.g., Drive sort and account actions
  in `ActionFactory`).
- **Expanded submenu component**: The showcase frame (`2278:12410`) depicts
  "With Submenu Expanded" by manually overlapping two `Context-menu` instances;
  there is no dedicated expanded-submenu state or chevron-down variant.
- **Hidden attribute**: `UIMenuElementAttributesHidden` is used in code but not
  modeled in Figma.

### 2. Token hygiene, hardcoded values, and legacy namespaces in Figma

- **Hardcoded colors & typography**:
  - `.base.context-menu-item` sublabel text color is hardcoded to `#78787a`
    across all variants (no variable bound).
  - `.base.context.menu.quick-action` `Selected=true` background fill is
    hardcoded to `#ededed` (Light) and `#121212` with `mix-blend-plus-lighter`
    (Dark), and its label uses hardcoded `SF Pro Medium 12/18` without font
    variables.
- **Reference tokens used directly**: Destructive red binds
  `bling/ref/color/iOS/red-2` (`#ff4245`) and quick-action default Light
  foreground binds `bling/ref/color/labels/label-7` (`#404040`) instead of
  semantic `bling/sys/*` tokens.
- **Legacy token namespaces**: Standalone `.base.item-list` binds
  `Scale/4x Scale/16` and `Scale/Radius/12` instead of `bling/shape/spacing/16`
  and `bling/shape/corner-radius/12`; `.base.context.menu.quick-action` icon
  binds `Typography/Symbol/Small-medium/*` instead of `bling/font/*`.
- **Redundant `Mode` variant axis**: `.base.context-menu-item`,
  `.base.context.menu.quick-action`, `.base.image-link`, and
  `.base.section-title` expose a `Mode` (`Light` | `Dark`) variant axis in
  addition to variable modes, primarily to toggle Figma blend modes
  (`mix-blend-plus-lighter` / `mix-blend-color-dodge`).

### 3. `.base.context-menu-item` authoring inconsistencies

- **Property spelling**: The disabled variant is named `Type=Disable` instead of
  `Type=Disabled`.
- **Blend mode mismatch**: In `Mode=Dark, Type=Destructive`, the trailing
  submenu indicator uses `mix-blend-color-dodge`, whereas the label, leading
  icon, and all other Dark variants use `mix-blend-plus-lighter`.
- **Flex alignment difference**: `Type=Disable` and `Type=Destructive` set
  vertical alignment to `justify-end`, while `Type=Default` uses
  `justify-center`.
- **Separator inset mismatch**: `.base.quick-actions` pads its separator `16px`
  inside a `10px`-padded container (`26px` total inset), whereas
  `.base.item-list` pads its separator `8px` inside a `16px`-padded container
  (`24px` total inset).

### 4. Stale pre-iOS 26 copy in Figma Guidance frame

- The `🚧 Guidance/Context-menu` frame (`3388:26541`) still references choosing
  between different separator sizes ("Don't: Use the large separator for every
  item") and includes a hidden pre-iOS 26 Materials guide. The updated iOS 26
  Liquid Glass `Context-menu` component uses only uniform `1px` vibrant
  separators between groups and no per-item hairlines.

______________________________________________________________________

## 6. Usage & UX Guidance

### 1. General Principles & Best Practices

- **Keep menus focused and relevant**: Include only the most relevant contextual
  actions for the tapped or long-pressed target. Do not surface rarely used or
  advanced settings inside a context menu.
- **Group actions by scope, up to 3 groups**: Organize related commands into
  logical sections separated by dividers, keeping a maximum of 3 groups per
  context menu and avoiding arbitrary splits between unrelated items.
- **Limit nesting to one submenu level**: Keep submenus shallow—at most one
  level deep—to avoid overly complex hierarchies.
- **Choose the right iOS presentation surface**:
  - Use a context menu for quick, transient, item-specific commands (such as
    opening a link in a new tab, copying a URL, or acting on a tab/bookmark) or
    toolbar overflow actions.
  - Use an Alert for critical confirmations or high-risk decisions (such as
    clearing browsing data).
  - Use an Action Sheet to confirm a destructive action, especially when the
    destructive flow is initiated from a menu itself.
  - Use a Bottom Sheet or Modal Sheet for multi-step workflows, text input, or
    complementary sub-panels that require more space.
- **Reserve destructive styling for irreversible or high-impact actions**: Place
  destructive commands (such as deleting or closing) in their own group at the
  end of the menu so users do not trigger them accidentally.
- **Do not attempt custom visual chrome**: iOS context menus are native system
  menus whose background material, typography, spacing, and animations follow
  the OS automatically; design within standard menu capabilities (titles,
  subtitles, icons, inline groups, submenus, disabled/destructive states, and
  optional previews).

### 2. Platform Consistency, Keyboard Controls & Accessibility (a11y)

- **Native UIKit integration**: Attach context menus via
  `UIContextMenuInteraction` (custom views),
  `tableView:contextMenuConfigurationForRowAtIndexPath:point:` /
  `collectionView:contextMenuConfigurationForItemAtIndexPath:point:` (lists and
  grids), `UIButton.showsMenuAsPrimaryAction = YES` (tap-triggered menus), or
  `ContextMenuConfigurationProvider` (web content). Build standard Chrome
  actions through `ActionFactory` / `BrowserActionFactory` so titles, symbols,
  and `MenuScenarioHistogram` metrics stay consistent across Bling.
- **VoiceOver & semantic attributes**: UIKit automatically exposes `UIMenu`
  sections, `UIAction.title`, `UIAction.subtitle`, `UIMenuElementStateOn`
  selection state, `UIMenuElementAttributesDisabled`, and
  `UIMenuElementAttributesDestructive` to VoiceOver and Switch Control. Keep
  action titles concise and self-explanatory without relying solely on icons.
- **Dynamic Type & Display Accommodations**: Native UIKit menus automatically
  scale text for Dynamic Type (wrapping/reflowing rows as needed) and adapt
  Liquid Glass / blur translucency when **Reduce Transparency**, **Increase
  Contrast**, or **Reduce Motion** are enabled. Custom preview view controllers
  (`LinkPreviewViewController`, `ImagePreviewViewController`) must use Dynamic
  Type fonts (`UIFontTextStyleFootnote`) and semantic colors
  (`kBackgroundColor`, `kTextSecondaryColor`, `kSeparatorColor`,
  `kWhiteBlackAlpha50Color`).
- **iPadOS pointer & hardware keyboard support**: UIKit automatically supports
  trackpad/mouse secondary click (right-click), Control-click, arrow-key
  navigation, Return/Space activation, and Escape dismissal on presented
  `UIMenu` instances.
- **Enterprise policy & disabled feedback**: When an action is blocked by
  enterprise policy or quota (e.g., `Save Image` or Gemini image actions in
  `ContextMenuConfigurationProvider`), set `UIMenuElementAttributesDisabled` and
  provide an explanatory `UIAction.subtitle` rather than silently failing on
  tap.

### 3. Icon Usage Guidelines

- **Use standard Bling symbol helpers**: Create action icons with
  `SymbolWithPointSize(symbol, kSymbolActionPointSize)` (`18pt`,
  `UIImageSymbolWeightMedium`, `UIImageSymbolScaleMedium`) so icon weight and
  scale match across menus.
- **Let UIKit control icon placement and tinting**: Pass standard monochrome SF
  Symbols or template custom symbols so UIKit automatically positions them
  (leading on iOS 26+, trailing on iOS 17–18) and applies system vibrancy,
  disabled dimming, and destructive red tinting. Only opt into
  `UIImageRenderingModeAlwaysOriginal` or `MakeSymbolMulticolor` when color
  carries semantic meaning (such as Tab Group color dots or multicolor folder
  indicators).
- **Be consistent within a menu**: Either pair every peer item in a menu with a
  clear, recognizable symbol, or omit icons (`image:nil`) consistently across
  purely textual option lists (such as sort orders or account pickers).
