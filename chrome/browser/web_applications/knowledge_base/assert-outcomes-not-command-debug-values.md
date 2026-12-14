---
name: webapps/assert-outcomes-not-command-debug-values
description: Assert public command results, registrar state, or UMA histograms in tests instead of reading internal command debug values or logs.
rubric: testing
severity: should_fix
---

<!-- Rationale: https://crbug.com/596092361#comment15 -->

**Rule.** Verify behavior in tests via public command outcomes
(`base::test::TestFuture` results), `WebAppRegistrar` state, or
`base::HistogramTester` UMA metrics, not by inspecting internal
`ToDebugValue()`, `GetDebugValue()`, `GetMutableDebugValue()`, or
`command_manager().log().GetEntries()`. Do not flag tests explicitly testing
`WebAppCommandManager` logging or debug value serialization.

**Why.** Command debug values and logs exist for `chrome://web-app-internals`
diagnostics and bug reports. Their dictionary keys and string shapes are not a
stable contract. Asserting on internal debug data couples tests to command
implementation details and breaks valid refactorings.

## Examples

Bad:

```cpp
const base::circular_deque<base::DictValue>& entries =
    provider().command_manager().log().GetEntries();
ASSERT_FALSE(entries.empty());
EXPECT_EQ(*entries.front().FindStringByDottedPath("!metadata.!name"),
          "FetchManifestAndInstallCommand");
```

Good:

```cpp
base::HistogramTester histogram_tester;
base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
    future;
provider().scheduler().InstallFromInfoWithParams(
    std::move(info), /*overwrite_existing_manifest_fields=*/false,
    webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON, future.GetCallback(),
    WebAppInstallParams());
EXPECT_EQ(future.Get<webapps::InstallResultCode>(),
          webapps::InstallResultCode::kSuccessNewInstall);
EXPECT_TRUE(provider().registrar_unsafe().AppMatches(
    future.Get<webapps::AppId>(),
    WebAppFilter::InstalledInOperatingSystemForTesting()));
histogram_tester.ExpectUniqueSample("WebApp.Install.Result", true, 1);
```
