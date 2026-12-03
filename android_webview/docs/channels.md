# Understanding WebView Channels

Since the introduction of WebView as an updatable APK in Android L, WebView has
had some conception of pre-release channels. The details of the implementation
of these channels has differed between different generations of WebView, and
this document explains those details.

Currently we only support Android Q and above for new WebView updates. If you
would like to learn about what we did for old OS versions, see [legacy OS
behavior](legacy-os-behavior.md).

## Standalone WebView (Android Q+)

For Android Q+, WebView and Chrome are separately installed APKs. Google builds
a separate package of WebView for each of the four Chrome channels: Stable,
Beta, Dev, and Canary. Users can find each of these four channels of WebView on
the Play Store and install them simultaneously on a single device. Users can use
the "WebView implementation" menu to choose which installed WebView the system
should use.

Standalone WebView APKs for these channels have a
[`versionCode`](/build/util/android_chrome_version.py) with a build variant
digit of `0` (`WEBVIEW_STABLE`).

Users may also choose to opt into the beta program for Android System WebView
(`com.google.android.webview`). Users in this track receive the "Open Beta"
build variant, which has the same version and behavior as WebView Beta but uses
WebView's stable channel package name. This variant has a
[unique `versionCode` value](/build/util/android_chrome_version.py) by using a
`1` (`WEBVIEW_BETA`) instead of a `0` as the build variant digit.

## See Also

- [Try out WebView beta](/android_webview/docs/prerelease.md)
- [Chrome Release
  Channels](https://www.chromium.org/getting-involved/dev-channel)
