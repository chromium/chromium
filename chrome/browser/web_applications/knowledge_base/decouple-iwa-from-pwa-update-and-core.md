---
name: webapps/decouple-iwa-from-pwa-update-and-core
description: >-
  Check core web_applications code against routing Isolated Web Apps through PWA
  manifest updates. Use IsolatedWebAppUpdateManager and signed web bundle jobs
  instead.
rubric: design
severity: should_fix
---

<!-- Rationale: https://crbug.com/596092361#comment9 -->

**Rule.** Never route Isolated Web Apps through `ManifestUpdateManager` or
standard PWA manifest update jobs (such as `ManifestSilentUpdateCommand`,
`FetchManifestAndUpdateCommand`, or `ManifestUpdateJob`). Route Isolated Web App
updates through `IsolatedWebAppUpdateManager` and signed web bundle jobs
instead.

**Do not flag.** Do not flag `WebAppFilter::IsIsolatedApp()` or
`WebAppFilter::IsIsolatedSubApp()` guards in core `web_applications/` code (such
as `compute_app_size_command.cc`, `navigation_capturing_settings_impl.cc`,
`web_app_tab_helper.cc`, and `web_app_registrar.cc`) or early-out guards in
`ManifestUpdateManager` that skip Isolated Web Apps.

**Why.** Isolated Web Apps have distinct packaging, trust, and update models
based on signed web bundles. Routing Isolated Web Apps into PWA manifest update
pipelines triggers unwanted silent-update or migration behavior.

## Examples

Bad:

```cpp
void ManifestUpdateManager::OnManifestSeenOnPrimaryPage(
    content::WebContents& web_contents,
    const blink::Manifest& manifest,
    base::PassKey<WebAppTabHelper>) {
  webapps::AppId app_id = GenerateAppIdFromManifest(manifest);
  // Routes IWAs through PWA manifest updates.
  if (provider_->registrar_unsafe().AppMatches(
          app_id, WebAppFilter::IsIsolatedApp())) {
    TriggerManifestUpdateProcess(web_contents, app_id);
    return;
  }
}
```

Good:

```cpp
void ManifestUpdateManager::OnManifestSeenOnPrimaryPage(
    content::WebContents& web_contents,
    const blink::Manifest& manifest,
    base::PassKey<WebAppTabHelper>) {
  webapps::AppId app_id = GenerateAppIdFromManifest(manifest);
  // IWAs update via IsolatedWebAppUpdateManager, not ManifestUpdateManager.
  if (provider_->registrar_unsafe().AppMatches(
          app_id, WebAppFilter::IsIsolatedApp())) {
    return;
  }
}
```
