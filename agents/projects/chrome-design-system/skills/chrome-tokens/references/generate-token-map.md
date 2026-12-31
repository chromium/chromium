---
name: generate-token-map
description: Maps Figma design tokens from per-platform figma-variables-*.md files to their equivalent Chromium identifiers for Desktop (C++ Views & WebUI CSS), Clank (Android), or Bling (iOS), and writes the formatted mapping table to references/tokens_*.md. Use this skill when asked to generate or update a platform's design token mapping table.
metadata:
  author: Chrome Design System Team
---

# Chrome Design System Token Map Generator

This skill maps Chrome Design System (CDS) Figma design variables and styles to
their canonical Chromium equivalents per platform:

- **Desktop**: `figma-variables-desktop.md` → `tokens_desktop.md` (C++ Views &
  WebUI CSS)
- **Clank (Android)**: `figma-variables-clank.md` → `tokens_clank.md` (Android
  XML attributes/macros/resources & `SemanticColorUtils.java`)
- **Bling (iOS)**: `figma-variables-bling.md` → `tokens_bling.md` (Objective-C
  `semantic_color_names.h`, SwiftUI `Color+Chrome.swift`, UIKit dynamic
  colors/text styles/materials & shared constants)

## Prerequisites

- **Chromium Repository**: Execute from inside the root directory of the
  Chromium repository (`//src/`).

______________________________________________________________________

## Workflow Decision Tree

```
[Select target platform: Desktop | Clank | Bling]
            │
            ▼
[Step 1: Read figma-variables-<platform>.md (+ dark values from Figma if syncing)]
            │
            ▼
[Step 2: Research & map platform code identifiers in Chromium]
            │
            ▼
[Step 3: Write formatted markdown table to tokens_<platform>.md]
            │
            ▼
[Step 4: Validate identifiers, TOC anchors, and report summary statistics]
```

______________________________________________________________________

## Step-by-Step Procedure

### Step 1: Read and Parse `figma-variables-<platform>.md`

Read the platform's catalog file and extract all tokens (plus dark-mode values
from the live Figma file when syncing):

- **Desktop** (`./figma-variables-desktop.md`, Figma file key
  `qj3RvxSvSMVdw4tcH8GVMX`, **396 tokens** across 5 sections):
  1. `Colors` (`desktop/sys/*`, `desktop/ref/*`, `desktop/admin/*`;
     `baseline/light` and `baseline/dark` modes from `🎨 Colors`; skip
     `desktop/ref/neutral-surface/*`, `gem/*`, and `gemini/*`)
  2. `Chrome typography` (`desktop/font`, `desktop/font_weight`,
     `desktop/font_size`, `desktop/line_height`)
  3. `Shape` (`desktop/corner-radius`, `desktop/spacing`)
  4. `Elevation` (`desktop/elevation/1/elevation/1..5`)
  5. `Styles` (`Text Styles`, `Effect Styles`, `Paint Styles`)
- **Clank (Android)** (`./figma-variables-clank.md`, Figma file key
  `PQmS9rgYHrRTXaLTy0u0O2`, **402 baseline-scoped tokens** across 5 sections):
  1. `Colors` (`Baseline` `Light`/`Dark`, `Static colors`, `Tab groups`, and
     `baseline/*` `Reference colors`; skip `Green Theme`, `Peony Theme`, and
     `themed/{green,peony}/*`)
  2. `Clank Typography` (`clank/font/*`)
  3. `Shape` (`clank/shape/corner_radius`, `clank/shape/spacing`)
  4. `Elevation` (`clank/elevation/*`)
  5. `Styles` (`Text Styles`, `Effect Styles`)
- **Bling (iOS)** (`./figma-variables-bling.md`, Figma file key
  `NneDzRUl2m5Q1meE24ehqq`, **935 active tokens** across 6 sections):
  1. `System Colors` (`System colors` `Light`/`Dark`: `bling/sys/*` and
     `bling/macro/*`; skip the hidden scratch `Theme` collection)
  2. `Reference Colors and Elevation` (`bling/ref/color/*`,
     `bling/ref/elevation`)
  3. `Bling Typography` (`bling/font/*`)
  4. `Shape` (`bling/shape/corner-radius`, `bling/shape/spacing`)
  5. `Elevation` (`bling/elevation/*`)
  6. `Styles` (`Text Styles`, `Effect Styles`, `Paint Styles`)

### Step 2: Map Equivalent Code Identifiers by Platform

#### Desktop: C++ (Views) and CSS (WebUI)

- **C++ Views**:
  - Colors (`desktop/sys/*`, `desktop/ref/*`): `ui/color/color_id.h`,
    `chrome/browser/ui/color/chrome_color_id.h` (`ui::kColorSys*`,
    `ui::kColorRef*`, `kColor*`), `ui/gfx/color_palette.h` (`gfx::kGoogle*`,
    `SK_ColorWHITE`, `SK_ColorBLACK`).
  - Typography: `ui/views/style/typography.h`,
    `ui/views/style/typography_provider.cc` (`views::style::STYLE_*`,
    `views::style::CONTEXT_*`, `gfx::Font::Weight::*`).
  - Spacing & Corner radius: `ui/views/layout/layout_provider.h`,
    `ui/views/layout/layout_provider.cc` (`views::ShapeSysTokens::*`,
    `views::Emphasis::*`).
  - Elevation & Shadows: `ui/gfx/shadow_value.h`, `ui/color/color_id.h`
    (`ui::kColorShadowValue*`, `views::Emphasis::kHigh`).
- **WebUI CSS**:
  - Colors & states: `ui/webui/resources/cr_elements/cr_shared_vars.css`,
    `ui/color/color_provider_utils.h` (`--color-sys-*`, `--color-ref-*` with no
    hyphen before digits per `ui::ConvertColorProviderColorIdToCSSColorId`,
    `--cr-focus-outline-color`, etc.).
  - Spacing, Corner radius & Elevation: `cr_shared_vars.css`
    (`--cr-card-border-radius`, `--cr-button-edge-spacing`,
    `--cr-section-padding`, `--cr-elevation-1..5`). Only cite variables defined
    in a shared stylesheet.

#### Clank (Android): XML Attributes, Macros, Resources & Java Methods

- **Colors & surfaces**:
  - `components/browser_ui/styles/android/java/res_color_macros/values/semantic_colors_dynamic.xml`
    (`@macro/*`),
    `components/browser_ui/theme/android/templates/res/values/themes.xml`
    (`?attr/color*`), and
    `components/browser_ui/styles/android/java/src/org/chromium/components/browser_ui/styles/SemanticColorUtils.java`
    (`SemanticColorUtils.get*(context)`).
  - Baseline palette & component colors:
    `ui/android/java/res/values/color_palette.xml` (`@color/baseline_*`,
    `@color/gm3_baseline_*`, `@color/google_logo_*`),
    `components/browser_ui/styles/android/java/res/values/colors.xml`
    (`@color/gm3_baseline_surface_tint` and component colors),
    `ui/android/java/res/values/semantic_colors_non_adaptive.xml`
    (`@color/default_scrim_color`), and
    `components/tab_groups/android/java/res/values/colors.xml`
    (`@color/tab_group_*_refresh`).
- **Typography**: `ui/android/java/res/values/dimens.xml` and `styles.xml`
  (`@dimen/text_size_*`, `@dimen/headline*`, `@style/TextAppearance.*`).
- **Spacing, Corner Radius & Elevation**:
  `ui/android/java/res/values/dimens.xml` and
  `components/browser_ui/styles/android/java/res/values/dimens.xml`
  (`@dimen/button_compat_corner_radius`, `@dimen/default_elevation_0`,
  `@dimen/dropdown_elevation`, plus `Ndp` literals for raw scale steps).

#### Bling (iOS): Objective-C, SwiftUI & UIKit

- **Colors & surfaces**:
  - `ios/chrome/common/ui/colors/semantic_color_names.h` / `.mm` and
    `ios/chrome/common/ui/colors/resources/Assets.xcassets/*.colorset/Contents.json`
    (`kPrimaryBackgroundColor`, `kTextPrimaryColor`, `kBlueColor`,
    `kStatic*Color`, etc., loaded via `[UIColor colorNamed:...]`).
  - SwiftUI extensions: `ios/chrome/common/ui/colors/Color+Chrome.swift`
    (`Color.primaryBackground`, `Color.textPrimary`, `Color.chromeBlue`, etc.,
    listed alongside the Obj-C constant where defined).
  - Tab groups:
    `ios/chrome/browser/shared/ui/util/color_palette/tab_group_color_palette.h`
    (`TabGroupColorPalette.*`) and `kTabGroup*Color` in
    `semantic_color_names.h`.
  - UIKit dynamic system colors: `UIColor.systemBackgroundColor`,
    `UIColor.secondarySystemGroupedBackgroundColor`, `UIColor.labelColor`,
    `UIColor.systemFillColor`, `UIColor.systemBlueColor`,
    `UIColor.separatorColor`, etc.
- **Typography & Symbols**:
  - UIKit Dynamic Type styles (`UIFontTextStyleLargeTitle`,
    `UIFontTextStyleTitle1..3`, `UIFontTextStyleHeadline`,
    `UIFontTextStyleSubheadline`, `UIFontTextStyleBody`,
    `UIFontTextStyleFootnote`, `UIFontTextStyleCaption1..2`), `UIFontWeight*`,
    `ios/chrome/common/ui/util/dynamic_type_util.h`, and
    `ios/chrome/browser/shared/ui/symbols/symbol_configurations.h`
    (`kSymbol*PointSize`).
- **Spacing & Corner Radius**:
  - `ios/chrome/common/ui/table_view/table_view_cells_constants.h`,
    `ios/chrome/common/ui/util/button_util.h`,
    `ios/chrome/common/ui/button_stack/button_stack_constants.h`,
    `ios/chrome/browser/shared/ui/util/layout_constants.h`,
    `UIButtonConfigurationCornerStyleCapsule`, plus `Npt` literals for raw scale
    steps.
- **Materials & Liquid Glass**:
  - `UIBlurEffectStyleSystem*Material*` and iOS 26+ `UIGlassEffect` /
    `glassButtonConfiguration` / `prominentGlassButtonConfiguration`.

If no matching identifier exists in Chromium or platform SDKs, use **(none)**.

### Step 3: Generate and Write `tokens_<platform>.md`

Structure each output Markdown file with:

- Platform title:
  - Desktop:
    `# Chrome Design System Token Mappings — Desktop (Figma to C++ & CSS)`
  - Clank: `# Chrome Design System Token Mappings — Clank (Figma to Android)`
  - Bling: `# Chrome Design System Token Mappings — Bling (Figma to iOS)`
- Introduction explaining modes, caveats, and **(none)**.
- Gitiles-compatible Table of Contents matching exact heading anchors (spaces →
  `-`, punctuation/slashes/hyphens inside tokens → `_`) plus a
  `Token Resolution Pipelines` entry.
- Sections and subsections mirroring `figma-variables-<platform>.md` with
  standard GitHub-flavored Markdown tables:
  - Desktop columns:
    `Figma Variable Name | Light Value | Dark Value | C++ Equivalent Identifier | CSS Equivalent Identifier`
  - Clank columns:
    `Figma Variable Name | Light Value | Dark Value | Clank (Android) Equivalent`
  - Bling columns:
    `Figma Variable Name | Light Value | Dark Value | Bling (iOS) Equivalent`
- Platform Mermaid `Token Resolution Pipelines` diagram at the end.

### Step 4: Validate and Summarize Results

Before finalizing:

1. Verify every cited Chromium symbol exists verbatim in the checkout (C++
   `kColor*`, WebUI `--color-*`/`--cr-*`, Android `@color/@dimen/@style/@macro`,
   `SemanticColorUtils.*`, iOS `k*Color`/`Color.*`/shared `CGFloat` constants).
2. Verify row counts match TOC badges and intro totals, and every TOC anchor
   resolves to its Gitiles heading anchor.
3. Run `git cl format` on staged files so Markdown tables are aligned.
4. Report total tokens processed, mapped counts per platform, and any caveats.
