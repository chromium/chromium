# Chrome on Android Icons (`//components/browser_ui/icons/android`)

This directory is the canonical home for shared Chrome on Android UI icon
drawables (`//components/browser_ui/icons/android:java_resources`).

## Where icons belong

- **Chrome UI icons (default)**: Add to
  `//components/browser_ui/icons/android:java_resources`.
- **WebView / `content` / `ui/android` shared icons (frozen exception)**:
  `//ui/android:ui_icons_resources` holds only the small set of icons shared
  with WebView and `ui/android` (which cannot depend on Material Components).
  Do not add Chrome-only icons to `ui/android`.
- **Feature-local icons**: Icons that reference feature-specific color macros
  or non-icon assets (illustrations, 9-patches, Autofill card art) stay in
  their feature resource targets.

## Icon XML conventions

### Monochrome Chrome UI icons

- **Source**: Prefer vector drawables (`<vector>`) sourced from
  [Google Symbols](https://fonts.google.com/icons) with
  `android:viewportWidth="960"` and `android:viewportHeight="960"`.
- **Naming**: Use style-agnostic names (`ic_<symbol>[_filled]_<dp>dp.xml`).
  Avoid style prefixes such as `gm3_` or `material_` so icon refreshes do not
  require renaming resources.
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
  Use `style=gm2`, `style=gm3`, `style=gs2`, or `style=custom` (for bespoke
  monochrome icons not sourced from Google Symbols).

### Exceptions

- **Multi-color / fixed-color icons**: Tag with `<!-- icon: multi-color -->` or
  `<!-- icon: fixed-color -->`. Do not set root `android:tint` or
  `?attr/colorControlNormal`.
- **Notification small icons (`ic_sys_*`)**: Status-bar notification stencils
  use opaque `<path android:fillColor="@android:color/white"/>` with no theme
  attributes or macros so SystemUI alpha masking works reliably.
- **WebView/UI-shared icons (`//ui/android:ui_icons_resources`)**: Keep root
  `android:tint="?android:attr/colorControlNormal"` with opaque white `<path>`
  fills so they resolve in non-AppCompat Material themes without multiplying
  explicit caller tints by `colorControlNormal`'s translucency.
