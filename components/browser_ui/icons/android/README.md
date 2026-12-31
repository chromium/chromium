# Chrome on Android Icons (`//components/browser_ui/icons/android`)

This directory is the canonical home for shared Chrome on Android UI icon
drawables (`//components/browser_ui/icons/android:java_resources`).

> [!TIP] Coding agents can use the
> [`add-android-icon`](../../../../agents/skills/add-android-icon/SKILL.md)
> skill to automate fetching, converting, normalizing, and registering icons
> according to the contract below.

## Where icons belong

- **Chrome UI icons (default)**: Add to
  `//components/browser_ui/icons/android:java_resources` (`java/res/drawable/`).
  Presubmit hard-bans raster images (`.png`, `.webp`, etc.) and raw `.svg` files
  here.
- **WebView / `content` / `ui/android` shared icons (frozen exception)**:
  `//ui/android:ui_icons_resources` (`ui/android/java/res_icons/`) holds only
  the small set of icons shared with WebView and `ui/android` (which cannot
  depend on Material Components) and is locked by presubmit. Do not add
  Chrome-only icons to `ui/android`.
- **Feature-local icons**: Icons that reference feature-specific color macros
  or non-icon assets (illustrations `> 48dp`, 9-patches, Autofill card art) stay
  in their feature resource targets.

## Browsing & choosing icons

- **Reuse existing icons first**: Before adding a new icon, browse existing
  drawables locally with:
  ```bash
  python3 tools/android/icons/generate_gallery.py -o /tmp/android_icon_gallery.html
  ```
  `normalize_icon.py` warns on stderr when normalized `pathData` duplicates an
  existing icon, and `checkxmlstyle` presubmits warn on upload. Reuse or
  consolidate identical icons into `//components/browser_ui/icons/android`
  instead of adding duplicates.
- **Supported Fonts Render API styles** (`400` weight, Outlined or Filled
  `--fill`, optical size `opsz` in `{20, 24, 40, 48}`, rendered onto
  `android:viewportWidth="960"` and `android:viewportHeight="960"`):
  - **Google Material 3 / Google Symbols (`--style gm3`, default)**: Outlined
    (`ROND=0`, `GRAD=0`) or Filled (`--fill`).
  - **Google Symbols 2 (`--style gs2`)**: Outlined or Filled (`--fill`, no
    `GRAD` or `ROND` axes).
- **Catalogs**: Browse public [Material Symbols](https://fonts.google.com/icons)
  (Material 3; shares most `--style gm3` symbol names), or for Googlers, find
  Google Symbols 2 icons at `go/icon`.
- **Custom monochrome icons (last resort)**: Use bespoke SVGs/XMLs only when no
  standard symbol fits; tag them with `<!-- icon: style=custom -->`.

## Icon XML conventions

### Monochrome Chrome UI icons

- **Naming**: Use style-agnostic names (`ic_<symbol>[_filled]_<dp>dp.xml`;
  optionally `ic_<name>_custom_<dp>dp.xml` for custom icons). Avoid style
  prefixes such as `gm3_`, `gs2_`, or `material_` so future icon refreshes do
  not require renaming resources or break overlays.
- **Tinting**: Put the default color on the `<path>` using
  `android:fillColor="@macro/default_icon_color"`. Do **not** set root
  `<vector android:tint="...">` or `?attr/colorControlNormal` (root
  `android:tint` is cleared by `ImageViewCompat.setImageTintList(view, null)`).
- **RTL**: Set `android:autoMirrored="true"` on directional glyphs.
- **Metadata header**: Record provenance in an XML comment so icons can be
  audited and batch-refreshed cleanly:
  ```xml
  <!-- icon: name=close style=gm3 wght=400 opsz=24 fill=0 -->
  ```
  Use `style=gm2`, `style=gm3`, `style=gs2`, or `style=custom`.

### Exceptions

- **Multi-color / fixed-color icons**: Tag with `<!-- icon: multi-color -->` or
  `<!-- icon: fixed-color -->`. Do not set root `android:tint` or
  `?attr/colorControlNormal`.
- **Notification small icons (`ic_sys_*`)**: Status-bar notification stencils
  use opaque `<path android:fillColor="@android:color/white"/>` with no theme
  attributes, macros, or `<gradient>` elements so SystemUI alpha masking works
  reliably.
- **WebView/UI-shared icons (`//ui/android:ui_icons_resources`)**: Keep root
  `android:tint="?android:attr/colorControlNormal"` with opaque white `<path>`
  fills so they resolve in non-AppCompat Material themes without multiplying
  explicit caller tints by `colorControlNormal`'s translucency.

## Tooling & call-site hygiene

- **Adding or normalizing XMLs**: Use `tools/android/icons/normalize_icon.py`
  (`--icon`, `--svg`, or `--in-place`) to generate compliant XML with the
  Chromium copyright header, provenance comment, and normalized attributes.
- **GN registration**: Add new drawables alphabetically to `sources` in
  `components/browser_ui/icons/android/BUILD.gn`, and ensure consumers depend on
  `//components/browser_ui/icons/android:java_resources` (or transitively via
  `//components/browser_ui/styles/android:java_resources` during migration).
- **Call-site tinting**:
  - Call `.mutate()` before mutating a shared `Drawable`'s tint or alpha in Java
    so `ConstantState` is never polluted across UI surfaces.
  - Pass an `ic_sys_*` resource to `Notification.Builder.setSmallIcon(...)` /
    `NotificationWrapperBuilder.setSmallIcon(...)` (enforced by `checkstyle`
    `NotificationSmallIconCheck`).
- **Verification**: Run `git cl presubmit --upload` to run `checkxmlstyle`,
  `checkstyle`, and directory `PRESUBMIT.py` checks.
