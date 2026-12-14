---
name: webapps/install-test-apps-with-test-utils
description: Install test web apps using standard test helpers or IsolatedWebAppBuilder instead of ScopedRegistryUpdate::CreateApp or CreateWebApp utilities.
rubric: testing
severity: should_fix
---

<!-- Rationale: https://crbug.com/596092361#comment14 -->

**Rule.** Install test web apps via standard helpers
(`test::InstallDummyWebApp()`, `test::InstallWebApp()`,
`test::InstallWebAppWithoutOsIntegration()`, `test::InstallForWebContents()`,
`InstallWebAppFromPage()`, `InstallWebAppFromPageGetBrowser()`,
`InstallWebAppFromManifest()`, `test::InstallPwaForCurrentUrl()`, or
`IsolatedWebAppBuilder`), not `ScopedRegistryUpdate::CreateApp()`,
`test::CreateWebApp()`, `test::CreateWebAppFromSyncProto()`, or
`test::CreateRandomWebApp()`. Do not flag core storage, sync proto, or registrar
unit tests that explicitly test serialization or raw registry behavior.

**Why.** `WebAppRegistryUpdate::CreateApp()` writes a raw `WebApp` object
directly into the registrar map. It skips install commands,
`PartitionedLockManager` locks, icon storage, OS integration, and
`WebAppInstallManager` observers. Standard helpers run the real install pipeline
and leave subsystems consistent.

## Examples

Bad:

```cpp
{
  ScopedRegistryUpdate update =
      fake_provider().sync_bridge_unsafe().BeginUpdate();
  std::unique_ptr<WebApp> app =
      test::CreateWebApp(GURL("https://example.com/"));
  update->CreateApp(std::move(app));
}
```

Good:

```cpp
// Unit tests:
webapps::AppId app_id = test::InstallDummyWebApp(
    profile(), "Example App", GURL("https://example.com/"));

// Browser tests needing the launched app browser window:
BrowserWindowInterface* app_browser =
    InstallWebAppFromPageGetBrowser(browser(), app_url);

// Isolated Web Apps:
std::unique_ptr<ScopedBundledIsolatedWebApp> bundle =
    IsolatedWebAppBuilder(ManifestBuilder()).BuildBundle();
ASSERT_OK_AND_ASSIGN(IsolatedWebAppUrlInfo url_info,
                     bundle->Install(profile()));
```
