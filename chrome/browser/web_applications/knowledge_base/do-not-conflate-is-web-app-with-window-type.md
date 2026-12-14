---
name: webapps/do-not-conflate-is-web-app-with-window-type
description: >-
  Check AppBrowserController::IsWebApp() and From() calls in WebApps UI code.
  Never infer BrowserWindowInterface::Type from web app controller presence.
rubric: correctness
severity: should_fix
---

<!-- Rationale: https://crbug.com/596092361#comment10 -->

**Rule.** Never infer `BrowserWindowInterface::Type` from
`AppBrowserController::IsWebApp(browser)` or
`AppBrowserController::From(browser)`. `IsWebApp(browser)` returns `true` for
`TYPE_APP`, `TYPE_APP_POPUP`, and app-opened `TYPE_FLOATING` windows, and
returns `false` for `TYPE_NORMAL`, `TYPE_POPUP`, normal-tab `TYPE_FLOATING`
Document Picture-in-Picture windows, and `TYPE_DEVTOOLS`. Never assume
`!IsWebApp(browser)` means `TYPE_NORMAL` or that `IsWebApp(browser)` excludes
popups or floating windows. Callers needing a specific window type must check
`browser->GetType()`. Do not flag callers that only ask whether `browser` has an
`AppBrowserController` without inferring window type.

**Why.** Treating `IsWebApp()` as equivalent to `TYPE_APP` or `!IsWebApp()` as
`TYPE_NORMAL` breaks windowing, menu, and navigation behavior for popups,
Document Picture-in-Picture `TYPE_FLOATING` windows, and DevTools windows.

## Examples

Bad:

```cpp
bool ShouldUseNormalTabbedBehavior(const BrowserWindowInterface* browser) {
  // Wrong: false for TYPE_POPUP, TYPE_DEVTOOLS, and normal-tab TYPE_FLOATING.
  return !AppBrowserController::IsWebApp(browser);
}

bool IsMainStandaloneAppWindow(const BrowserWindowInterface* browser) {
  // Wrong: also true for TYPE_APP_POPUP and app-opened TYPE_FLOATING.
  return AppBrowserController::IsWebApp(browser);
}
```

Good:

```cpp
bool ShouldUseNormalTabbedBehavior(const BrowserWindowInterface* browser) {
  return browser->GetType() == BrowserWindowInterface::TYPE_NORMAL;
}

bool IsMainStandaloneAppWindow(const BrowserWindowInterface* browser) {
  return AppBrowserController::IsWebApp(browser) &&
         browser->GetType() == BrowserWindowInterface::TYPE_APP;
}
```
