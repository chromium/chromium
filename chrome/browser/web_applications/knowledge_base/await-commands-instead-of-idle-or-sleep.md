---
name: webapps/await-commands-instead-of-idle-or-sleep
description: Wait on async WebApps work with TestFuture, WebAppPageWaiter, test observers, or AwaitAllCommandsCompleteForTesting instead of RunUntilIdle or fixed-duration sleeps.
rubric: testing
severity: should_fix
---

<!-- Rationale: https://crbug.com/596092361#comment13 -->

**Rule.** Wait on async WebApps work via `base::test::TestFuture`,
`test::WebAppPageWaiter::WaitAndFlushCommands()`, explicit `WebAppTest*Observer`
classes (`WebAppTestInstallObserver`, `WebAppTestUninstallObserver`,
`WebAppTestManifestUpdatedObserver`), or
`provider().command_manager().AwaitAllCommandsCompleteForTesting()`. Never use
`base::RunLoop::RunUntilIdle()`, `content::RunAllTasksUntilIdle()`,
`base::PlatformThread::Sleep()`, or fixed-duration `base::OneShotTimer` or
`PostDelayedTask()` sleeps to wait for commands or async WebApps work.

**Do not flag.** Do not flag `FlushForTesting()` on non-provider Mojo
interfaces, `base::RunLoop::Run()` driven by an explicit completion callback
(such as `run_loop.QuitClosure()`), or `RunUntilIdle()` used solely for
non-`WebAppProvider` work (such as flushing a `MockCallback`).

**Why.** `RunUntilIdle()` and fixed timers do not wait for `WebAppCommand`
instances blocked on `PartitionedLockManager` locks or `WebContents` loads.
Catch-all waits hide timing races and produce flaky tests. Explicit futures,
observers, and command-manager barriers synchronize on the exact completion
condition.

## Examples

Bad:

```cpp
provider().scheduler().InstallFromInfoWithParams(
    std::move(info), /*overwrite_existing_manifest_fields=*/false,
    webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON,
    base::DoNothing(), WebAppInstallParams());
// Flaky: RunUntilIdle() does not wait for locked commands or page loads.
base::RunLoop().RunUntilIdle();

// Or flushing all tasks arbitrarily after triggering a page load:
content::RunAllTasksUntilIdle();
```

Good:

```cpp
base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
    future;
provider().scheduler().InstallFromInfoWithParams(
    std::move(info), /*overwrite_existing_manifest_fields=*/false,
    webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON, future.GetCallback(),
    WebAppInstallParams());
EXPECT_EQ(future.Get<webapps::InstallResultCode>(),
          webapps::InstallResultCode::kSuccessNewInstall);

// Wait for navigation, manifest processing, and pending commands in browser tests:
EXPECT_TRUE(test::WebAppPageWaiter(web_contents)
                .ExpectUrl(app_url)
                .ExpectManifest()
                .WaitAndFlushCommands());
```
