---
name: generate-token-map
description: Maps all Figma design tokens from figma-variables.md to their equivalent C++ (Views) identifiers, CSS (WebUI) variables, and Clank (Android) resource attributes/macros/methods in Chromium, and saves the formatted mapping table to the assets directory of the Chrome Design System project. Use this skill when asked to generate or update the design token mapping table.
metadata:
  author: Chrome Design System Team
---

# Chrome Design System Token Map Generator

This skill maps Chrome Design System (CDS) Figma design variables to their
canonical C++ (Views/UI), CSS (WebUI), and Clank (Android) equivalents in the
Chromium codebase and generates a comprehensive Markdown reference file
(`tokens.md`).

## Prerequisites

- **Chromium Repository**: This skill should be executed from inside the root
  directory of the Chromium repository source code (`//src/`).

______________________________________________________________________

## Workflow Decision Tree

```
[Read figma-variables.md]
           │
           ▼
[Step 1: Extract all Figma design variables across all categories]
           │
           ▼
[Step 2: Research & map equivalent C++ (Views) identifiers]
           │
           ▼
[Step 3: Research & map equivalent CSS (WebUI) variables]
           │
           ▼
[Step 4: Research & map equivalent Clank (Android) macros, attributes, and Java APIs]
           │
           ▼
[Step 5: Write the formatted markdown table to tokens.md]
           │
           ▼
[Step 6: Report summary statistics (total count & unmapped variables)]
```

______________________________________________________________________

## Step-by-Step Procedure

### Step 1: Read and Parse `figma-variables.md`

1. Read `./figma-variables.md` using `view_file`.
2. Extract all Figma design tokens (e.g., **396 tokens** across **5 sections**
   matching the Figma collections and styles, with subsections per Figma
   variable path group):
   1. `Colors` (`desktop/sys/*`, `desktop/ref/*`, `desktop/admin/*`)
   2. `Chrome typography` (`desktop/font`, `desktop/font_weight`,
      `desktop/font_size`, `desktop/line_height`)
   3. `Shape` (`desktop/corner-radius`, `desktop/spacing`)
   4. `Elevation` (`desktop/elevation/1/elevation/1..5`)
   5. `Styles` (`Text Styles`, `Effect Styles`, `Paint Styles`)
3. Identify any variables that cannot be mapped due to empty definitions in
   Figma.
4. `figma-variables.md` lists light values only. For color tokens, read the
   `baseline/dark` value of each variable from the `🎨 Colors` collection in the
   Figma file (file key `qj3RvxSvSMVdw4tcH8GVMX`) for the **Dark Value** column.

### Step 2: Map Equivalent C++ Identifiers (Views / UI Layer)

For each Figma variable, identify the matching C++ identifier in Chromium. Note
that C++ names will not be identical to Figma variable names, but will contain
similar words:

- **Color tokens (`desktop/sys/*`, `desktop/ref/*`)**: Search
  `ui/color/color_id.h` and `chrome/browser/ui/color/chrome_color_id.h` for
  `ui::kColorSys*`, `ui::kColorRef*`, `kColor*`, etc.
- **Static & Palette colors**: Search `ui/gfx/color_palette.h` for
  `gfx::kGoogle*`, `SK_ColorWHITE`, `SK_ColorBLACK`, etc.
- **Typography tokens (`desktop/font/*`, `desktop/font_size/*`,
  `desktop/line_height/*`, composite styles)**: Search
  `ui/views/style/typography.h` and `ui/views/style/typography_provider.cc` for
  `views::style::STYLE_*`, `views::style::CONTEXT_*`, `gfx::Font::Weight::*`,
  etc.
- **Spacing tokens (`desktop/spacing/*`) & Corner radius
  (`desktop/corner-radius/*`)**: Search `ui/views/layout/layout_provider.h` and
  `ui/views/layout/layout_provider.cc` for `views::ShapeSysTokens::*`,
  `views::Emphasis::*`, etc.
- **Elevation & Shadows (`desktop/elevation/*`)**: Search
  `ui/gfx/shadow_value.h` and `ui/color/color_id.h` for `ui::kColorShadowValue*`
  and `views::Emphasis::kHigh`.

If no matching identifier can be found, the result should be **(none)**.

### Step 3: Map Equivalent CSS Variables (WebUI Layer)

For each Figma variable, identify the closest matching CSS variable or token in
Chromium WebUI:

- **System colors & state colors**: Search
  `ui/webui/resources/cr_elements/cr_shared_vars.css` and
  `ui/color/color_provider_utils.h` for CSS variables such as `--color-sys-*`,
  `--cr-focus-outline-color`, `--cr-hover-background-color`, etc.
- **Typography & Icon sizes**: Search WebUI shared variables for font and icon
  size variables, and only use variables that are defined in a shared
  stylesheet.
- **Corner radius & Spacing**: Search `cr_shared_vars.css` for
  `--cr-card-border-radius`, `--cr-button-edge-spacing`, `--cr-section-padding`,
  etc.
- **Elevation & Shadows**: Search `cr_shared_vars.css` for `--cr-elevation-1`,
  `--cr-elevation-2`, `--cr-elevation-3`, etc.

If no matching CSS variable can be found, the result should be **(none)**.

### Step 4: Map Equivalent Clank (Android) Attributes, Macros & Java Methods

For each Figma variable, identify the closest matching resource or resolver in
Clank:

- **Color tokens & surface tokens**: Search
  `components/browser_ui/styles/android/java/res/values/semantic_colors_dynamic.xml`
  for `@macro/*` (e.g. `@macro/default_bg_color`,
  `@macro/default_card_bg_color`), `?attr/color*` (e.g. `?attr/colorSurface`,
  `?attr/colorSecondaryContainer`), and
  `components/browser_ui/styles/android/java/src/org/chromium/components/browser_ui/styles/SemanticColorUtils.java`
  for Java resolvers (`SemanticColorUtils.getDefaultBgColor(context)`,
  `SemanticColorUtils.getColorSurfaceContainer(context)`).
- **Typography & Fonts**: Search `ui/android/java/res/values/dimens.xml` and
  `styles.xml` for `@dimen/text_size_*`, `@dimen/headline_size_*`,
  `@dimen/*_leading`, and `@style/TextAppearance.*`.
- **Spacing & Dimensions**: Search `ui/android/java/res/values/dimens.xml` and
  `components/browser_ui/styles/android/java/res/values/dimens.xml` for
  `@dimen/button_bar_stacked_margin`, `@dimen/modal_dialog_control_*`, etc.
- **Corner Radius**: Search `ui/android/java/res/values/dimens.xml` for
  `@dimen/button_compat_corner_radius`, `@dimen/popup_bg_corner_radius_*`,
  `@dimen/bookmark_bar_chip_corner_radius`,
  `@dimen/default_favicon_corner_radius`.
- **Elevation**: Search `ui/android/java/res/values/dimens.xml` and
  `components/browser_ui/styles/android/java/res/values/dimens.xml` for
  elevation dimens (e.g. `@dimen/default_elevation_0`,
  `@dimen/dropdown_elevation`).

If no matching Clank token can be found, the result should be **(none)**.

### Step 5: Generate and Write `tokens.md`

1. Structure the output Markdown file with:
   - A clear title:
     `# Chrome Design System Token Mappings (Figma to C++, CSS & Clank Android)`
   - An explanatory introduction.
   - A `> [!WARNING]` callout box at the top explicitly listing any unmappable
     Figma variables (e.g., variables with empty definitions in
     `figma-variables.md`).
   - 5 top-level Markdown sections (plus subsections) corresponding to the
     collections and styles in `figma-variables.md`.
   - Standard GitHub-flavored Markdown tables for each category with the
     columns:
     - `Figma Variable Name`
     - `Light Value` (`baseline/light`)
     - `Dark Value` (`baseline/dark`; `—` for tokens without color modes)
     - `C++ Equivalent Identifier`
     - `CSS Equivalent Identifier`
     - `Clank (Android) Equivalent`
2. Save the formatted file to `./tokens.md` using `write_to_file` with
   `Overwrite: true`.

### Step 6: Summarize Results to the User

After creating `tokens.md`:

- State the **total number of Figma tokens** processed (e.g., 396 tokens across
  5 sections).
- Summarize how many variables were successfully mapped to C++ identifiers, CSS
  variables, and Clank Android tokens.
- Highlight any variables that could not be mapped and were called out in the
  warning section.
