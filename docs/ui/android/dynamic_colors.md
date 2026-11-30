# How to Develop With Dynamic Colors

## Background

[Dynamic Color](https://m3.material.io/styles/color/dynamic-color) is a feature introduced as part of Android S (aka Android 12/API 31) and Material You in which applications can be themed using a custom color palette extracted from the user's wallpaper.

## How does it work?

Chrome's themes inherit from `Theme.Material3Expressive.*` and provide color attributes that correspond to the Material "color roles." During `#onCreate()`, [`ChromeBaseAppCompatActivity#applyThemeOverlays()`](https://source.chromium.org/chromium/chromium/src/+/main:chrome/android/java/src/org/chromium/chrome/browser/ChromeBaseAppCompatActivity.java;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb;l=599) calls [`DynamicColors#applyToActivityIfAvailable()`](https://github.com/material-components/material-components-android/blob/master/lib/java/com/google/android/material/color/DynamicColors.java) to override those attributes with colors extracted from the user's wallpaper. When the user sets a custom NTP theme color or background image, Chrome passes a seed color into the same `DynamicColors` API through [`NtpCustomizationUtils#applyDynamicColorToActivity()`](https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/ntp_customization/java/src/org/chromium/chrome/browser/ntp_customization/NtpCustomizationUtils.java;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb;l=447) instead. Other activities can call `DynamicColors#applyToActivityIfAvailable()` directly in `#onCreate()`. Any UI surface that references the color role attributes then gets dynamically colored.

Because `DynamicColors` attaches a theme overlay to the activity, resolving dynamic color attributes requires an activity or themed `Context`, not the application `Context`. See the [Material Components Android color guide](https://github.com/material-components/material-components-android/blob/master/docs/theming/Color.md) for the list of color role attributes.

Initially the Activity Theme sets up a mapping of "baseline" colors so that these attributes work on devices before Android S. Once the `DynamicColors#applyToActivityIfAvailable()` call is made, this change is applied at runtime. Using one of the color attributes, `colorPrimary`, as an example:
```
?attr/colorPrimary -> @color/baseline_primary_40 -> #0B57D0
```
becomes
```
?attr/colorPrimary -> @android:color/system_primary_light -> #616200
```
once dynamic colors are applied on Android 14+. On Android 12 and 13, it resolves through `@android:color/system_accent1_600` instead.


## How to…

Basically, the app UI surfaces need to directly or indirectly reference the color role attributes rather than color resources. There are different ways to achieve this depending on the situation.


### Semantic names

Semantic names are used to color the UI components that share the same meaning or role consistently throughout the application. For example, `default_icon_color` can be used almost anywhere to tint a primary icon. A list of common semantic names can be found in [semantic_colors_dynamic.xml](https://source.chromium.org/chromium/chromium/src/+/main:components/browser_ui/styles/android/java/res/values/semantic_colors_dynamic.xml;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb). Before we needed to support dynamic colors, semantic names were defined as `@color` resources that could reference other colors. Now that the colors need to reference attributes, it is not possible to continue using `@color`s because Android does not support referencing an `?attr` from a `@color`, so now we use `@macro`s or color state lists.

UX mocks should contain semantic color names, and should be the level of detail eng needs to start implementation. Sometimes the semantic name may not exist in the code base yet, in which case it'll typically need to be mapped to both an adaptive baseline value and a color role attribute. Googlers can view [go/mapping-dynamic-colors-clank-mocks](http://go/mapping-dynamic-colors-clank-mocks) for more detailed steps of mapping colors from Figma mocks.

#### Macros

In xml, semantic names for dynamic colors are defined using `<macro>` tags. A macro is replaced with the value it holds at the build time, similar to the C++ macros. Googlers can learn more about macros [here](http://go/aapt2-macro). Macros can be used in xml to color views and drawables similarly to the color resources (`@color/`) or theme attributes (`?attr/`). Unlike colors, macros are not resources. So, macros cannot be declared in non-default configurations, e.g. `values-night`.


##### Utility methods

At the time of writing, there is no support for macros in Java code. So, we have created utility classes with static methods to access the semantic names in code. For example, if a semantic name is defined as [`@macro/default_bg_color`](https://source.chromium.org/chromium/chromium/src/+/main:components/browser_ui/styles/android/java/res/values/semantic_colors_dynamic.xml;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb;l=9) in xml, it would also have a utility method [`SemanticColorUtils#getDefaultBgColor(Context)`](https://source.chromium.org/chromium/chromium/src/+/main:components/browser_ui/styles/android/java/src/org/chromium/components/browser_ui/styles/SemanticColorUtils.java;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb;l=40) in Java.


##### Location

While the most common semantic names are defined in [`semantic_colors_dynamic.xml`](https://source.chromium.org/chromium/chromium/src/+/main:components/browser_ui/styles/android/java/res/values/semantic_colors_dynamic.xml;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb), feature or surface specific semantic names can be defined in their relative modules or directories. Then, they can reference other macros or directly reference theme attributes. For example, [`overlay_panel_bar_background_color`](https://source.chromium.org/chromium/chromium/src/+/main:chrome/android/java/res/values/colors.xml;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb;l=35) is defined in `chrome/android/` and references `@macro/default_bg_color`, a common semantic name. If this semantic color needs to be accessed from Java code, a utility method can be added to the utility class for that directory, e.g. [ChromeSemanticColorUtils](https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/ui/android/theme/java/src/org/chromium/chrome/browser/ui/theme/ChromeSemanticColorUtils.java;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb).


#### Color state lists

Color state lists are defined using the `<selector>` tag and are usually used to update the visual representation of the views based on their state, e.g. enabled vs disabled. Unlike `<color>` resources, color state lists can reference `?attr` attributes and macros. Because they are Android resources rather than build-time macros, you can also use a single-item color state list when a dynamic color needs different attributes in configurations such as `color-night/`, e.g. [`bottom_sheet_bg_color`](https://source.chromium.org/chromium/chromium/src/+/main:components/browser_ui/styles/android/java/res/color/bottom_sheet_bg_color.xml;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb). Color state lists can be used to color surfaces as long as they point to dynamic colors, e.g. [`default_text_color_accent1_tint_list`](https://source.chromium.org/chromium/chromium/src/+/main:components/browser_ui/styles/android/java/res/color/default_text_color_accent1_tint_list.xml;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb). On API 29 to 32, avoid using color state lists directly as `android:background` or inside `<gradient>` drawables. A `color-night/` color state list used as `android:background` crashes on API 29 in night mode, plain `View` backgrounds hit `ColorStateListDrawable` bugs on API 29 and 30, and `<gradient>` colors render magenta through API 32.


### Surface colors

[Surface colors](https://m3.material.io/styles/color/roles) are tone-based Material 3 theme attributes configured in [`themes.xml`](https://source.chromium.org/chromium/chromium/src/+/main:components/browser_ui/theme/android/templates/res/values/themes.xml;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb;l=29) and inherited from `Theme.Material3Expressive.*`:
* Base roles: `?attr/colorSurface`, `?attr/colorSurfaceDim`, and `?attr/colorSurfaceBright`.
* Container roles, from lowest to highest emphasis: `?attr/colorSurfaceContainerLowest`, `?attr/colorSurfaceContainerLow`, `?attr/colorSurfaceContainer`, `?attr/colorSurfaceContainerHigh`, and `?attr/colorSurfaceContainerHighest`.

Because surface colors are standard theme attributes, you can reference them directly in xml layouts, styles, macros, color state lists, and `<shape>` drawables such as [`oval_surface_1`](https://source.chromium.org/chromium/chromium/src/+/main:components/browser_ui/widget/android/java/res/drawable/oval_surface_1.xml;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb). In Java, use a semantic helper when one exists, or call [`SemanticColorUtils`](https://source.chromium.org/chromium/chromium/src/+/main:components/browser_ui/styles/android/java/src/org/chromium/components/browser_ui/styles/SemanticColorUtils.java;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb;l=247) methods such as `getColorSurface(Context)` and `getColorSurfaceContainer(Context)`.


### Illustrations

Illustrations often require a wider range of colors than what the Material color roles allow. To accommodate this, we provide [a palette](https://source.chromium.org/chromium/chromium/src/+/main:components/browser_ui/styles/android/java/res/values-v31/colors.xml;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb;l=11) of `material_*` `@color` resources. On API 31+, these point to Material's `@color/material_dynamic_*` palette, which maps to the [Android system color resources](https://developer.android.com/reference/android/R.color#system_accent1_0). For older API levels, [these colors](https://source.chromium.org/chromium/chromium/src/+/main:ui/android/java/res/values/color_palette.xml;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb;l=160) point to the baseline palette. For an example, see [`downloads_empty_state_illustration.xml`](https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/download/internal/android/java/res/drawable/downloads_empty_state_illustration.xml;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb), whose `@color/empty_state_asset_*` colors map to `material_*` tones in `values/` and `values-night/`.

Note: Android and Material use different values to represent the colors on the tonal palette. Material tonal values have a range of 0 (black) to 100 (white), and Android has a range of 0 (white) to 1000 (black). Chrome's `material_*` palette resources use the Material scale.


### Launcher widgets

Set `android:theme="@style/Theme.Chromium.Widget"` on a widget's root layout, e.g. [`bookmark_widget.xml`](https://source.chromium.org/chromium/chromium/src/+/main:chrome/android/java/res/layout/bookmark_widget.xml;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb;l=12). On API 31+, [`Theme.Chromium.Widget`](https://source.chromium.org/chromium/chromium/src/+/main:chrome/android/java/res/values-v31/styles.xml;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb;l=9) inherits from Material's dynamic day/night theme and falls back to [`Theme.BrowserUI.DayNight`](https://source.chromium.org/chromium/chromium/src/+/main:chrome/android/java/res/values/styles.xml;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb;l=650) on older versions. With that theme set, widget layouts and drawables can reference Material color attributes directly or through color state lists such as [`widget_bg`](https://source.chromium.org/chromium/chromium/src/+/main:chrome/android/java/res/color/widget_bg.xml;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb).

When resolving widget colors in Java, wrap the `Context` with `new ContextThemeWrapper(context, R.style.Theme_Chromium_Widget)` before calling `SemanticColorUtils`, as in [`BookmarkWidgetServiceImpl`](https://source.chromium.org/chromium/chromium/src/+/main:chrome/android/java/src/org/chromium/chrome/browser/bookmarkswidget/BookmarkWidgetServiceImpl.java;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb;l=701). See Android's [Enhance your widget](https://developer.android.com/develop/ui/views/appwidgets/enhance#dynamic-colors) guide for platform details.


## Non-dynamic colors

Not all colors can or should be dynamic. Some examples are migration-to-dynamic-colors-is-work-in-progress surfaces, incognito surfaces, and WebView. Non-dynamic colors still follow the semantic name pattern to keep colors consistent throughout Chrome. They are typically defined in [semantic_colors_adaptive.xml](https://source.chromium.org/chromium/chromium/src/+/main:ui/android/java/res/values/semantic_colors_adaptive.xml;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb), which contains colors that adapt to day and night modes and are suffixed with `_baseline` to indicate that they are not dynamic, or [semantic_colors_non_adaptive.xml](https://source.chromium.org/chromium/chromium/src/+/main:ui/android/java/res/values/semantic_colors_non_adaptive.xml;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb) which do not adapt for day night mode and may be used for e.g. incognito coloring.


### Migration-to-dynamic-colors-is-work-in-progress

The majority of highly visible surfaces in Chrome on Android have been migrated to fully support dynamic colors. However there's also a long tail of surfaces that were not updated. If you notice anything like this on a surface you own or maintain, please look at migrating those colors to dynamic colors. Otherwise, you can file a bug using [this link](https://issues.chromium.org/issues/new?component=1456659).


### Incognito surfaces

Incognito surfaces should not be dynamically colored. Instead, they should be colored using the night mode baseline colors. In xml, this means using colors such as `default_icon_color_light` instead of macros or attributes. In Java, use [`IncognitoColors`](https://source.chromium.org/chromium/chromium/src/+/main:components/browser_ui/styles/android/java/src/org/chromium/components/browser_ui/styles/IncognitoColors.java;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb) or the incognito-aware helpers in [`ChromeColors`](https://source.chromium.org/chromium/chromium/src/+/main:components/browser_ui/styles/android/java/src/org/chromium/components/browser_ui/styles/ChromeColors.java;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb) to switch between dynamic colors and night mode baseline colors based on `isIncognito`.

In dedicated incognito windows, [`ChromeTabbedActivity`](https://source.chromium.org/chromium/chromium/src/+/main:chrome/android/java/src/org/chromium/chrome/browser/ChromeTabbedActivity.java;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb;l=6341) skips `DynamicColors` and applies [`ThemeOverlay.BrowserUI.TabbedMode.Incognito`](https://source.chromium.org/chromium/chromium/src/+/main:components/browser_ui/theme/android/templates/res/values/themes.xml;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb;l=427), so theme attributes resolve to night mode baseline colors.


### Colors used by WebView

Dynamic colors depend on the theme attributes defined in a `Context`'s `Theme`. In the case of WebView, the Context is not controlled by Chrome but by the embedder application. We cannot be sure that the embedder application is going to provide all attributes required by our dynamic color implementation. For this reason, any UI surface that can be depended on by WebView should avoid using dynamic colors. For shared widgets like [ButtonCompat](https://source.chromium.org/chromium/chromium/src/+/main:ui/android/java/src/org/chromium/ui/widget/ButtonCompat.java;drc=62af73c7ea41bb8538b6025274e5e3c7783bc8eb;l=42), the colors can be injected through the constructor, or a custom styleable attribute can be used to manipulate the colors when the widget is used within Chrome.

Colors and widgets that are shared between WebView and Chrome are typically defined in the `ui/android` directory. If this is not the case for a color or widget, they can be moved to `components/browser_ui`.


## Getting colors and drawables

Pass a themed `Context` from an activity or view, rather than the application `Context`, so `?attr` references resolve with dynamic colors applied. These are the commonly used methods in Chrome:
* `Context#getColor(int)`: Used to get `@color` resources, including non-dynamic colors, `material_*` palette colors, and the default color for color state lists.
* `Context#getColorStateList(int)`: Used to get color state lists.
* `AppCompatResources#getDrawable(Context, int)`: Used to get drawables.
