# Content Settings UI in Desktop

[TOC]

## Overview

Content Settings are settings pages that live under `chrome://settings/content`.
They provide the user with information about the status of sites' capabilities
and allow configuring defaults and site exceptions.

Behind the scenes, these pages are implemented as [Lit](https://lit.dev/)
(`CrLitElement`) web components.

All content settings pages live in this folder. Key entry points include:

*   [site_settings_page.ts](https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/resources/settings/site_settings/site_settings_page.ts)
    is the main Content Settings landing page (`chrome://settings/content`).
*   [all_sites.ts](https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/resources/settings/site_settings/all_sites.ts)
    lists all sites that have stored data or permissions
    (`chrome://settings/content/all`).
*   [site_details.ts](https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/resources/settings/site_settings/site_details.ts)
    displays detailed permissions and storage usage for a particular origin.

## Strings

User-visible strings must go through internationalization (`i18n`) helpers so
they are localized properly:

```html
<site-details-permission
    .category="${ContentSettingsTypes.SOUND}"
    icon="settings:volume-up" id="sound"
    label="$i18n{siteSettingsSound}">
</site-details-permission>
```

```html
<cr-button class="action-button" @click="${this.onResetSettingsClick_}">
  $i18n{siteSettingsSiteResetAll}
</cr-button>
```

```html
<div slot="body">
  ${this.i18n('siteSettingsSiteResetConfirmation', this.pageTitle)}
</div>
```

The string IDs are mapped in
[settings_localized_strings_provider.cc](https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/ui/webui/settings/settings_localized_strings_provider.cc)
to `IDS_` Chrome resource string IDs.

## Updating prefs

If a control directly backs a Chrome preference, bind `pref-key` so the control
automatically observes and updates the preference through `PrefService`:

```html
<settings-toggle-button id="toggle" class="two-line"
    label="$i18n{siteSettingsPdfDownloadPdfs}"
    pref-key="plugins.always_open_pdf_externally">
</settings-toggle-button>
```

If an element needs to observe a preference in TypeScript, inherit from
`PrefServiceObserverMixinLit` and register observers via `addPrefObserver()` or
`mirrorPref()` inside `connectedCallback()`.

For site-specific exceptions and content-setting defaults managed by the
browser backend, use `this.browserProxy` (from `SiteSettingsMixinLit`), declared
in [site_settings_browser_proxy.ts](https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/resources/settings/site_settings/site_settings_browser_proxy.ts)
and handled in [site_settings_handler.h](https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/ui/webui/settings/site_settings_handler.h).

## Conditional & platform-specific rendering

Use Lit conditional expressions in `.html.ts` templates to conditionally render
sections at runtime:

```ts
${this.enableExperimentalFeature_ ? html`
  <site-details-permission .category="${ContentSettingsTypes.MIXEDSCRIPT}"
      icon="settings:insecure-content" id="mixed-script"
      label="$i18n{siteSettingsInsecureContent}">
  </site-details-permission>
` : ''}
```

To restrict code or markup to specific platforms at build time, use Grit
`<if expr="...">` directives (`// <if expr="...">` in TypeScript and
`<if expr="...">` inside HTML templates):

```html
<if expr="is_chromeos">
  <cr-link-row @click="${this.onManageAndroidAppsClick_}"
      label="$i18n{androidAppsManageAppLinks}" external>
  </cr-link-row>
</if>
```
