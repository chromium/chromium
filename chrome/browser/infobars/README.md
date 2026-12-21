# Desktop InfoBars (`BrowserInfoBarManager`)

This directory contains the centralized Desktop InfoBar framework and utilities
for working with [infobars](/components/infobars/README.md) in `chrome/browser`.

## IMPORTANT: How to Create or Migrate a Desktop InfoBar

**DO NOT** create new subclasses of `ConfirmInfoBarDelegate` or
`SimpleAlertInfoBarDelegate` for Desktop Chrome, and **DO NOT** call
`CreateConfirmInfoBar()`, `CreateSimpleAlertInfoBar()`, or
`ConfirmInfoBar::Create()` directly.

All new and migrated Desktop infobars **must** use the centralized declarative
framework via `infobars::InfoBarSpec` and `infobars::BrowserInfoBarManager`.

---

## Core Architecture

* **`infobars::InfoBarSpec` & `InfoBarSpec::Builder`**
  ([`infobar_spec.h`](infobar_spec.h)): Declaratively defines an infobar's
  appearance and behavior, including its `InfoBarIdentifier`, message text or
  template (`SetMessageText()` / `SetMessageTextTemplate()`), icon
  (`SetIcon()`), buttons (`AddOkButton()` / `AddCancelButton()`), links,
  priority (`SetPriority()`), promotional policy gating (`SetIsPromotional()`),
  and lifecycle scope (`InfoBarScope::kTab` or `InfoBarScope::kGlobal`).
* **`infobars::BrowserInfoBarManager`**
  ([`browser_infobar_manager.h`](browser_infobar_manager.h)): A browser-process
  global feature (`BrowserInfoBarManager::From(g_browser_process)`) that stores
  registered `InfoBarSpec` definitions and manages showing, hiding, active-tab
  mirroring (for global infobars), and UMA metrics.
* **`infobars::InfoBarShowParams`** ([`infobar_spec.h`](infobar_spec.h)):
  Optional per-show overrides for values only known when the infobar is
  triggered (e.g., dynamic `message_text`, template `substitutions`, or
  instance-specific button/link/result callbacks).
* **Central Registry**
  ([`//chrome/browser/ui/infobars/browser_infobar_registry.cc`](/chrome/browser/ui/infobars/browser_infobar_registry.cc)):
  Where `InfoBarSpec` instances are built and registered on startup via
  `RegisterInfoBars()` (or `RegisterPreProfileInitInfoBars()` for early startup
  infobars).

---

## Step-by-Step Guide for Creating a New Desktop InfoBar

> **Note for New InfoBars vs. Migrations:**
> If you are creating a **new** infobar with the centralized framework, a
> migration study / feature flag (`IsInfoBarMigrated()`, `infobar_features.h`,
> or `fieldtrial_testing_config.json`) is **not** needed. Register the spec
> unconditionally in `browser_infobar_registry.cc` and call
> `BrowserInfoBarManager::Show()` directly. (`IsInfoBarMigrated()` is only used
> when migrating pre-existing legacy infobars that retain a legacy fallback).

### 1. Define the Identifier
Add a new identifier to `infobars::InfoBarDelegate::InfoBarIdentifier` in
[`//components/infobars/core/infobar_delegate.h`](/components/infobars/core/infobar_delegate.h)
and add the corresponding entry to the `InfoBarIdentifier` enum in
[`//tools/metrics/histograms/metadata/browser/enums.xml`](/tools/metrics/histograms/metadata/browser/enums.xml).

### 2. Register the `InfoBarSpec`
In [`//chrome/browser/ui/infobars/browser_infobar_registry.cc`](/chrome/browser/ui/infobars/browser_infobar_registry.cc),
`RegisterInfoBars()` runs in `PostBrowserStart()`, after `CreateProfile()`
and `browser_creator_->Start()` (including `AddInfoBarsIfNecessary()`).
Register any InfoBar that can be shown synchronously during profile creation
or initial browser window startup in `RegisterPreProfileInitInfoBars()`.
This includes callbacks that may run synchronously. Use `RegisterInfoBars()`
only for display paths that run after `PostBrowserStart()`.

```cpp
auto spec =
    InfoBarSpec::Builder(InfoBarDelegate::MY_FEATURE_INFOBAR_DELEGATE)
        .SetMessageText(l10n_util::GetStringUTF16(IDS_MY_FEATURE_INFOBAR_TEXT))
        .SetIcon(vector_icons::kInfoOutlineIcon)
        .SetScope(InfoBarScope::kTab)
        .AddOkButton(
            l10n_util::GetStringUTF16(IDS_MY_FEATURE_OK_BUTTON),
            base::BindRepeating([](content::WebContents* web_contents) {
              // Handle acceptance.
            }))
        .Build();
browser_infobar_manager->Register(std::move(spec));
```

### 3. Show (and Hide) the InfoBar
In your feature's trigger call site (e.g., the feature controller, navigation
observer, tab helper, or startup flow where the infobar should be displayed or
dismissed), call `BrowserInfoBarManager` instead of creating a delegate or
calling `ContentInfoBarManager::AddInfoBar()`:

* **Tab-Scoped InfoBar (`InfoBarScope::kTab`):**
  ```cpp
  auto* manager = infobars::BrowserInfoBarManager::From(g_browser_process);
  if (tabs::TabInterface* tab =
          tabs::TabInterface::MaybeGetFromContents(web_contents)) {
    manager->Show(tab, infobars::InfoBarDelegate::MY_FEATURE_INFOBAR_DELEGATE);
  }
  ```
  If runtime values (such as dynamic strings, template substitutions, or state
  bound to a callback) are needed, pass `infobars::InfoBarShowParams`:
  ```cpp
  infobars::InfoBarShowParams params;
  params.message_text = dynamic_message;
  manager->Show(tab, infobars::InfoBarDelegate::MY_FEATURE_INFOBAR_DELEGATE,
                std::move(params));
  ```

* **Global InfoBar (`InfoBarScope::kGlobal`):**
  ```cpp
  auto* manager = infobars::BrowserInfoBarManager::From(g_browser_process);
  manager->ShowGlobally(
      infobars::InfoBarDelegate::MY_FEATURE_INFOBAR_DELEGATE);
  ```
  To scope a global infobar to a specific `Profile` (allowing multiple profiles
  to show the same identifier concurrently and auto-evicting on profile
  destruction), use `ShowForProfile()` and the profile-scoped `Hide()`:
  ```cpp
  manager->ShowForProfile(
      profile, infobars::InfoBarDelegate::MY_FEATURE_INFOBAR_DELEGATE);
  ```

* **Hiding an InfoBar Programmatically:**
  ```cpp
  // For a tab-scoped InfoBar:
  manager->Hide(web_contents,
                infobars::InfoBarDelegate::MY_FEATURE_INFOBAR_DELEGATE);

  // For a profile-scoped InfoBar:
  manager->Hide(profile,
                infobars::InfoBarDelegate::MY_FEATURE_INFOBAR_DELEGATE);

  // For a global InfoBar (hides all process-wide and profile-scoped instances):
  manager->Hide(infobars::InfoBarDelegate::MY_FEATURE_INFOBAR_DELEGATE);
  ```

### 4. Promotional InfoBars and Enterprise Policy (`PromotionsEnabled`)

For infobars that are promotional in nature (e.g., prompting to set Chrome as
default, pin to taskbar, or explore promotional features), mark the spec with
`.SetIsPromotional(true)` in `InfoBarSpec::Builder`.

`BrowserInfoBarManager` centrally checks promotional specs against the
`PromotionsEnabled` enterprise policy (`prefs::kPromotionsEnabled` in
`local_state`). When disabled, promotional infobars are automatically
suppressed across `Show()`, `Replace()`, and `ShowGlobally()`, and the
`InfoBar.Centralized.SuppressedByPolicy` histogram is recorded.

> **Note on Policy Dynamic Refresh:**
> Policy suppression is checked at show time (`Show()`, `Replace()`,
> `ShowGlobally()`). Dynamic refreshes of the promotional policy do not
> auto-close already-visible infobars mid-session to avoid abruptly dismissing
> a prompt the user may actively be reading. Dynamic refreshes apply to any
> newly triggered infobars and take full effect for existing sessions on next
> browser restart.

---

## Legacy Utilities (Do Not Use in New Code)

<!-- TODO(https://crbug.com/512837934): Update this section and remove the
IsInfoBarMigrated() note above once all desktop infobar migrations complete and
the burndown list in ConfirmInfoBarCreationAllowlist is removed. -->

* `confirm_infobar_creator.h` (`CreateConfirmInfoBar`),
  `simple_alert_infobar_creator.h` (`CreateSimpleAlertInfoBar`), and
  `ConfirmInfoBar::Create()` are legacy creation entry points gated at compile
  time by `base::PassKey<ConfirmInfoBarCreationAllowlist>`
  ([`confirm_infobar_creation_allowlist.h`](confirm_infobar_creation_allowlist.h)).
  They are retained only for internal use by `BrowserInfoBarManager`, permanent
  architectural exceptions (`GetPassKey()`), and the burndown list of
  unmigrated infobars (`GetPassKeyForMigration()`). Do not add new callers or
  allowlist entries.

