---
id: 2026-11-12-android-auto-minted-twa-e2e
title: 'Design: Android 17 Auto-Minted TWA End-to-End Tests'
project: components/webapps
author: dmurph@chromium.org
status: draft
date: '2026-11-12'
bug: b:581835118, b:577227466
---

<!--
**Agent Preamble:**
> **CRITICAL:** Before authoring code or updating tests, read
> `/components/webapps/AGENTS.md` and
> `/components/webapps/docs/android_testing_guide.md`.
> Keep `id` and `date` set to the creation date. When `status` becomes
> `"implemented"`, add `completion_date: "YYYY-MM-DD"` to the frontmatter.

**Execution Plans:**
*   `../plans/2026-11-12-android-auto-minted-twa-e2e-plan.md`
-->

# Design: Android 17 Auto-Minted TWA End-to-End Tests

## 1. Context and Goals

**Problem formulation:** On Android 17 (`CINNAMON_BUN`),
[`TwaInstaller`](/components/webapps/browser/android/twa_installer.cc) delegates
web app installation to the OS `WebAppManager` service
(`com.google.android.webapp`). The OS service mints and installs an APK
(`com.android.webapp<hash>`) behind an interactive `InstallConfirmActivity`
consent dialog. Standard Chromium CQ bots run Android 16 or older images that
lack this OS service. Previously,
[`TwaInstallerIntegrationTest`](/chrome/android/javatests/src/org/chromium/chrome/browser/webapps/TwaInstallerIntegrationTest.java)
used a fake delegate that skipped `WebAppManager` and launched a single-UID tab
inside Chrome. That hermetic path did not verify real OS APK generation, user
consent, cancellation, separate-UID isolation, or browser package attribution.

**Background:** Mobile Bundled App compliance on Android forbids any OS setting
that bypasses `InstallConfirmActivity` in userdebug or CTS-compatible builds.
Real-OS end-to-end (E2E) tests must drive `InstallConfirmActivity` semantically
through in-process `UiDevice` calls. Initial work on branch
`twa-installer-real-os-e2e` ([CL 8799234](https://crrev.com/c/8799234))
validated this design on the `ci/android-17-x64-rel` builder with 3/3 passes.
That review also uncovered critical OS integration invariants and three bugs in
[`AddToHomescreenCoordinator`](/components/webapps/browser/android/add_to_homescreen_coordinator.cc).

**Goals:**

1. Keep fast hermetic Chrome-seam coverage active across all Android SDK levels
   (`SDK <= 36` on standard CQ bots).
2. Verify real OS APK generation through the real OS `WebAppManager.install()`
   API, user confirmation, and dialog cancellation on Android 17+ images.
3. Confirm separate-UID package attribution (`Process.myUid() != mintedUid`) and
   cross-process launch into `org.chromium.chrome.tests` in standalone mode.
4. Fix the dangling raw pointer `content::WebContents*`, shortcut ordering, and
   Java coordinator lifetime in
   [`AddToHomescreenCoordinator`](/components/webapps/browser/android/add_to_homescreen_coordinator.cc).
5. After the updated WebApp Mainline module for Android 17 rolls, prepare
   real-OS E2E tests for manifest capabilities on minted TWAs.

**Non-Goals:**

1. Do not modify Android OS `WebAppManager` or `InstallConfirmActivity` code to
   skip user consent dialogs.
2. Do not replace host-side Robolectric tests in
   [`TwaInstallerTest`](/components/webapps/browser/android/java/src/org/chromium/components/webapps/TwaInstallerTest.java)
   or standard WebAPK test suites.
3. Do not test Play Store release signatures or live lookups of public Digital
   Asset Links on instrumentation bots.

## 2. Proposed Architecture

The test harness pairs a fast hermetic mode on older SDK bots with a real-OS
instrumentation mode on Android 17+ devices. Both modes start from
`ChromeTabbedActivity` and invoke `AddToHomescreenCoordinator` to reach
`TwaInstaller`. On SDK 36 and below, `InstallDelegateForTesting` intercepts the
call before `WebAppManager` and routes a synthetic intent into Chrome.

On Android 17+ devices with the `WebApp` Mainline module, `TwaInstaller` calls
the real `WebAppManager.install()` system API. In-process `UiDevice` selectors
locate and click the `InstallConfirmActivity` button, and an observer captures
the returned package name. After test overrides for Digital Asset Links apply,
the test launches the minted package and verifies standalone mode inside
`org.chromium.chrome.tests`.

```mermaid
flowchart TD
    A["ChromeTabbedActivity"] -->
    B["AddToHomescreenCoordinator (WeakDocumentPtr)"]
    B --> C["TwaInstaller (C++ and Java)"]
    D{"SDK Level and Module Check"}
    C --> D
    D -->|"Hermetic (SDK <= 36)"| E["InstallDelegateForTesting"]
    E --> F["Synthetic Launch (Chrome UID)"]
    D -->|"Real OS (SDK >= 37)"| G["WebAppManager.install()"]
    G --> H["InstallConfirmActivity (UiDevice Click)"]
    H -->|"Confirm"| I["Minted APK (com.android.webappHASH)"]
    I --> J["Cross-UID Launch (org.chromium.chrome.tests)"]
    J --> K["CustomTabActivity (Standalone TWA Mode)"]
    H -->|"Cancel"| L["Observer Receives RESULT_CANCELLED_BY_USER"]
```

### Platforms Affected

- [ ] Windows
- [ ] Mac
- [ ] Linux
- [ ] ChromeOS
- *Android Form Factors:*
  - [x] Android (Smartphones/Tablets)
  - [x] Chrome Custom Tabs (CCT)
  - [ ] Android WebView
- [ ] iOS

This architecture applies to Android 17+ smartphones, tablets, and Android
Desktop builds that ship the `WebApp` Mainline module.

### Process & Thread Model

1. **Chrome Browser UI Thread:** `ChromeTabbedActivity`,
   `AddToHomescreenCoordinator`, `TwaInstaller`, and `ChromeOriginVerifier` run
   on Chrome's UI thread. `WebAppManager.install()` uses
   `PostTask.getUiUserVisibleExecutor()` to deliver completion results back on
   Chrome's UI thread.
2. **Android Instrumentation Thread:** `TwaInstallerIntegrationTest` runs JUnit
   assertions, polls `UiDevice` selectors, and waits on `CallbackHelper`
   barriers off the UI thread.
3. **OS WebApp Service Process:** `com.google.android.webapp.service` (or
   `com.google.android.webapp`) fetches manifest resources over HTTP, mints the
   APK, and hosts `InstallConfirmActivity`.
4. **Minted TWA Process:** The installed `com.android.webapp<hash>` package
   executes under its own Linux UID and launches back into
   `org.chromium.chrome.tests`.

### Data Models & Schemas

1. **`WebAppInstallRequest` and `InstallResultObserver`:** `TwaInstaller` builds
   a `WebAppInstallRequest` from the title and the manifest URL. The test
   observer (`@Nullable ObjIntConsumer<@Nullable String>`) receives
   `(packageName, resultCode)`. `RESULT_SUCCESS` supplies a package name and
   `RESULT_CANCELLED_BY_USER` supplies `null`. This observer runs only on the
   `WebAppManager.install()` path because `InstallDelegateForTesting` returns
   early.
2. **Minted APK Metadata:** `WebAppApkGenerator` stamps
   `android.support.customtabs.trusted.LAUNCHING_BROWSER` with the caller
   package name (`org.chromium.chrome.tests`).
3. **`AddToHomescreenEventCallback` Lifetime Data:**
   `AddToHomescreenCoordinator` binds `content::WeakDocumentPtr` from
   `GetPrimaryMainFrame()->GetWeakDocumentPtr()` into `RecordEventForAppMenu`
   instead of a raw `content::WebContents*` pointer.

### API Surface & Mojo Interfaces

This design adds no `.mojom` interfaces and changes no renderer-browser IPC
contracts. It updates one C++ signature and adds one Java test seam:

1. In Java: `TwaInstaller.setInstallResultObserverForTesting` adds a test-only
   static observer hook (`@Nullable ObjIntConsumer<@Nullable String>`).
2. In C++: `AddToHomescreenCoordinator::RecordEventForAppMenu` takes a
   `content::WeakDocumentPtr` first parameter and validates `rfh->IsActive()`.

This C++ change keeps downward layering rules intact under
`/components/webapps/browser/DEPS` and
`/components/webapps/browser/android/DEPS`.

## 3. Alternatives Considered

1. **OS system setting to skip `InstallConfirmActivity`:** Tests can toggle a
   global flag to auto-approve system install prompts. We reject this option
   because Mobile Bundled App compliance on Android prohibits consent bypasses
   on userdebug or CTS-compatible builds.
2. **External scripts for `adb shell uiautomator dump`:** A test runner can
   parse XML window hierarchies from outside the Chrome process. We reject this
   option because `ChromeJUnit4ClassRunner` owns the sole `UiAutomation`
   connection, so external dumps return empty hierarchies.
3. **Pre-installed test TWA APKs:** Instrumentation can rely solely on
   pre-installed `org.chromium.twa.test` helper APKs. We reject this option
   because static APKs cannot verify `WebAppManager` APK generation, dynamic
   manifest extraction, or user cancellation flows.

## 4. Core Principle Considerations

### Speed & Efficiency

- **Main Thread Impact:** Production code adds only a document active check and
  a nullable observer check. All `UiDevice` queries run on the instrumentation
  thread.
- **Startup & Critical Paths:** This design adds zero work to Chrome startup,
  navigation, or display paths.
- **Memory Footprint:** Small (`<= 100 KB`). The observer seam stores one
  nullable reference during tests, and the document check adds one
  `WeakDocumentPtr`.
- **Binary Size:** Minimal impact. The test observer follows standard
  `TwaInstaller` test-hook patterns, and C++ adds zero test seams.
- **Other Resources:** Real-OS tests carry `@LargeTest`, `@DoNotBatch`, and
  `@MinAndroidSdkLevel(Build.VERSION_CODES.CINNAMON_BUN)` annotations so
  standard CQ bots skip them with zero CPU or emulator cost.

### Security

- **Threat Model:** Minted TWA APKs run as separate unprivileged packages under
  distinct OS UIDs. `WebAppApkGenerator` binds `LAUNCHING_BROWSER` to
  `callingPackage`. That metadata prevents unintended browser redirects in test
  builds.
- **Rule of Two:** N/A: Chrome parses no new untrusted binary formats in a
  privileged process because the OS WebApp service mints APKs.
- **Attack Surface:** Test teardown validates captured package names against the
  `SAFE_PACKAGE_NAME` regex before `pm uninstall` runs. `SAFE_PACKAGE_NAME`
  accepts both `com.android.webapp` and `com.google.android.webapp` prefixes. It
  excludes the minter and service packages, and permits only alphanumeric, dot,
  or underscore characters. Test DAL overrides (`CommandLine` switch and
  `spoofVerification`) never activate in user builds and reset in `tearDown()`.

### Stability & Simplicity

1. **Document Navigation Safety:** `content::WeakDocumentPtr` and
   `rfh->IsActive()` prevent a UAF crash or stale `appinstalled` event if the
   user closes or navigates the tab during `InstallConfirmActivity`.
2. **UI Hierarchy Churn Guard:** Compose animations in `InstallConfirmActivity`
   can invalidate nodes mid-query, so `clickInstallConfirmButton` retries inside
   a bounded `StaleObjectException` loop.
3. **Deterministic Test Cleanup:** `tearDown()` removes the `CommandLine`
   switch, finishes `CustomTabActivity`, dismisses leftover minter dialogs,
   stops minter services, uninstalls minted APKs, and restores
   `enable_webapp_minter`.

## 5. Privacy, Enterprise & A11y

### Privacy

N/A: This design covers test infrastructure and coordinator lifetime fixes with
no user data collection or Incognito storage changes.

### Enterprise

N/A: This design introduces no enterprise policies and changes no
administrator-configured browser behavior.

### Accessibility (A11y)

N/A: This design adds no new Chrome UI, and the test interacts with existing OS
Compose semantics.

## 6. Metrics & Rollout Plan

### Success & Regression Metrics

1. Track pass rates of `TwaInstallerIntegrationTest` on phone
   (`ci/android-17-x64-rel`) and desktop (`ci/android-desktop-x64-rel-17-tests`)
   builders.
2. Verify that `Webapp.Install.DisplayMode2` records `DisplayMode.STANDALONE` on
   both hermetic and real-OS confirmed installs, and zero records on canceled
   installs.
3. Verify zero `AddToHomescreenCoordinator` crashes and zero stale
   `appinstalled` events in `AddToHomescreenInstallTest` and
   `AddToHomescreenAddShortcutTest`.

### Rollout & Finch

N/A: This design adds no Finch experiment and relies on the existing
`ANDROID_AUTO_MINTED_TWA` feature flag in tests.

## 7. Test Plan

1. **Java Host-Side Unit Tests (`components_junit_tests`):** Verify
   `setInstallResultObserverForTesting` success and cancellation callbacks
   inside `testStart_InstallSuccess` and `testStart_InstallCancelledByUser` in
   [`TwaInstallerTest`](/components/webapps/browser/android/java/src/org/chromium/components/webapps/TwaInstallerTest.java)
   under Robolectric `CINNAMON_BUN`. Run:
   `tools/autotest.py -C out/<Dir> components/webapps/browser/android/java/src/org/chromium/components/webapps/TwaInstallerTest.java`
2. **Java TWA Coordinator E2E Tests (`chrome_public_test_apk`):** Run six
   batched tests in
   [`AddToHomescreenInstallTest.java`](/chrome/android/javatests/src/org/chromium/chrome/browser/webapps/AddToHomescreenInstallTest.java).
   These tests verify app-menu installs, tab closure, navigation, and app-banner
   accept, cancel, and failure flows with zero C++ test seams. Run:
   `tools/autotest.py -C out/<Dir> chrome/android/javatests/src/org/chromium/chrome/browser/webapps/AddToHomescreenInstallTest.java`
3. **Java Shortcut Regression Test (`chrome_public_test_apk`):** Add
   `testAddShortcutWithAutoMintedTwaEnabledDoesNotCrash` to
   [`AddToHomescreenAddShortcutTest.java`](/chrome/android/javatests/src/org/chromium/chrome/browser/webapps/AddToHomescreenAddShortcutTest.java).
   This test checks shortcut dialog completion when auto-minted TWA is active.
   Run:
   `tools/autotest.py -C out/<Dir> chrome/android/javatests/src/org/chromium/chrome/browser/webapps/AddToHomescreenAddShortcutTest.java`
4. **Android Instrumentation Tests (`chrome_public_test_apk`):** Keep
   `ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE` (`--disable-fre`) on
   `TwaInstallerIntegrationTest` to bypass startup dialogs. Hermetic tests run
   on all SDKs, while real-OS confirmation, cancellation, and capability tests
   run on Android 17+ images. Run phone tests:
   `tools/autotest.py -C out/<Dir> chrome/android/javatests/src/org/chromium/chrome/browser/webapps/TwaInstallerIntegrationTest.java`.
   Run desktop tests (`is_desktop_android = true`):
   `tools/autotest.py -C out/<DesktopDir> chrome/android/javatests/src/org/chromium/chrome/browser/webapps/TwaInstallerIntegrationTest.java`.

## 8. Detailed Implementation Breakdown

### Real-OS Instrumentation Harness & Verified Discoveries

1. **Single `UiAutomation` Connection:** `ChromeJUnit4ClassRunner` holds the
   process-wide `UiAutomation` connection during test execution. External
   `adb shell uiautomator dump` commands therefore return an empty hierarchy.
   Instead, `UiDevice.getInstance(InstrumentationRegistry.getInstrumentation())`
   runs in-process, reuses that active connection, and reads Compose semantics
   cleanly.
2. **Android 17 Package & Button Variants:** On Android 17 emulator build
   `CE2A.260420.050`, `InstallConfirmActivity` runs under
   `com.google.android.webapp.service` with the positive button label `"Allow"`.
   Newer AOSP `main` builds run under `com.google.android.webapp` with the
   positive button label `"Install"`. `TwaInstallerIntegrationTest` matches
   package names with `^com\.(google\.)?android\.webapp(\.service)?\z` and
   buttons with case-insensitive `Install|Allow` or `Cancel`.
   `SAFE_PACKAGE_NAME` accepts both `com.android.webapp` and
   `com.google.android.webapp` prefixes. It excludes minter and service packages
   before `pm uninstall` runs. Because Compose puts click handlers on an
   ancestor container, `clickInstallConfirmButton` traverses `.getParent()`
   until `isClickable()` is true inside a `StaleObjectException` loop.
3. **Deterministic Test-Browser Selection:** When `WebAppApkGenerator` mints an
   APK, it writes `android.support.customtabs.trusted.LAUNCHING_BROWSER` equal
   to the caller package name (`org.chromium.chrome.tests`). Then
   `getLaunchIntentForPackage` returns an intent that routes directly to
   Chrome-under-test instead of pre-installed `com.android.chrome`.
4. **`OriginVerifier` Local Host Check:** In Milestone `[2/N]`, tests use
   `127.0.0.1` and `DISABLE_DIGITAL_ASSET_LINK_VERIFICATION` because
   `MockCertVerifierRuleAndroid` only mocks TLS inside Chrome. The external OS
   `WebApp` service runs outside Chrome's process. In Milestone `[3/N]`,
   plain-HTTP `localhost` allows tests to run without
   `DISABLE_DIGITAL_ASSET_LINK_VERIFICATION` once the rolled WebApp module
   supports `localhost` intent-filters. For synchronous
   `wasPreviouslyVerified()` checks, tests either call `spoofVerification` or
   serve the runtime minted certificate fingerprint from
   `PackageUtils.getCertificateSHA256FingerprintForPackage(mintedPkg)` at
   `/.well-known/assetlinks.json`.
5. **Emulator Readiness & Cleanup:** `TwaInstallerIntegrationTest` checks
   `isWebAppMinterInstalled` via `Assume.assumeTrue`, saves and sets
   `settings put global enable_webapp_minter 1`, and sends `KEYCODE_WAKEUP` and
   `wm dismiss-keyguard`. Its `@After` `tearDown()` finishes the launched
   `CustomTabActivity`, dismisses and force-stops all four minter package
   variants, uninstalls `SAFE_PACKAGE_NAME` packages, and restores
   `enable_webapp_minter`. The four minter packages are
   `com.google.android.webapp`, `com.google.android.webapp.service`,
   `com.android.webapp`, and `com.android.webapp.service`.
6. **Cross-UID Content Provider:** Content-URI requests from
   `ChromePublicTestSupport.apk` (`org.chromium.chrome.tests.support`, GN target
   `chrome_public_test_support_apk`) provide a genuine three-UID grant hop.
   Sibling Chain 2A ([CL 8810894](https://crrev.com/c/8810894)) adds
   `TestCrossUidLaunchActivity` and `TestCrossUidContentProvider` and remains
   unlanded off `origin/main`. `TestCrossUidLaunchActivity` accepts an arbitrary
   `targetIntent` extra to target dynamically minted `com.android.webapp<hash>`
   packages. If `org.chromium.chrome.tests` owns the `ContentProvider`, Chrome
   already holds intrinsic read access to its own URI. This self-ownership masks
   bugs where the intermediate minted TWA APK drops
   `FLAG_GRANT_READ_URI_PERMISSION` or `ClipData` when it forwards intents.

### Prior `AddToHomescreenCoordinator` Fixes

CL review revealed three lifetime and ordering bugs in
[`AddToHomescreenCoordinator`](/components/webapps/browser/android/add_to_homescreen_coordinator.cc).
In `AddToHomescreenCoordinator::OnDataAvailable`, the `AppType::TWA` branch
passed
`base::BindRepeating(&AddToHomescreenCoordinator::RecordEventForAppMenu, data_fetcher_->web_contents())`
into `TwaInstaller::Install`. That branch also passed `java_coordinator_`
directly to `Java_AddToHomescreenCoordinator_onFlowCompleted`, which
synchronously destroys the native coordinator.

Meanwhile, `RecordEventForAppMenu` accepted a raw `content::WebContents*`
pointer. A user can close or navigate the tab during `InstallConfirmActivity`.
When `TwaInstaller` completes later, it hits a destroyed `WebContents*` or a new
document. In addition, `OnUserTitleAvailable` returned early for `AppType::TWA`
before it applied the `Create shortcut` override, causing `OnDataAvailable` to
hit `CHECK(mediator_)`. Finally, `OnDataAvailable` lacked a local Java reference
across `onFlowCompleted`, and `ShowForAppBanner` lacked `WebContents`
preconditions.

To resolve these issues without C++ test seams:

1. In `AddToHomescreenCoordinator`, link the prerequisite fix
   [CL 8810696](https://crrev.com/c/8810696).
2. `OnUserTitleAvailable` and `OnDataAvailable` require non-null
   `web_contents()` and `GetPrimaryMainFrame()` via `CHECK`.
3. In `OnUserTitleAvailable`, if `app_menu_type_ ==`
   `AppBannerSettingsHelper::APP_MENU_OPTION_ADD_TO_HOMESCREEN`, the method sets
   `app_type = AppType::SHORTCUT` before the `app_type == AppType::TWA` early
   return. This order matches `OnDataAvailable` and prevents a crash on
   `CHECK(mediator_)`.
4. `OnUserTitleAvailable` and `OnDataAvailable` bind
   `data_fetcher_->web_contents()->GetPrimaryMainFrame()->GetWeakDocumentPtr()`
   into `RecordEventForAppMenu`.
5. `RecordEventForAppMenu` takes `content::WeakDocumentPtr`, resolves
   `RenderFrameHost* rfh = document_ptr.AsRenderFrameHostIfValid()`, and returns
   early if `rfh` is null or `!rfh->IsActive()`.
6. `OnDataAvailable` retains a `base::android::ScopedJavaLocalRef<jobject>` copy
   of `java_coordinator_` across
   `Java_AddToHomescreenCoordinator_onFlowCompleted`.
7. `ShowForAppBanner` enforces `CHECK(weak_manager)` and
   `CHECK(weak_manager->web_contents())` preconditions.
8. Six batched tests in
   [`AddToHomescreenInstallTest.java`](/chrome/android/javatests/src/org/chromium/chrome/browser/webapps/AddToHomescreenInstallTest.java)
   and `testAddShortcutWithAutoMintedTwaEnabledDoesNotCrash` in
   [`AddToHomescreenAddShortcutTest.java`](/chrome/android/javatests/src/org/chromium/chrome/browser/webapps/AddToHomescreenAddShortcutTest.java)
   verify all flows end-to-end with zero C++ test seams.

### Target File Map

1. `/components/webapps/browser/android/java/src/org/chromium/components/webapps/TwaInstaller.java`:
   Exposes `setInstallResultObserverForTesting` and notifies it when
   `WebAppManager.install()` completes
   ([CL 8799234](https://crrev.com/c/8799234)).
2. `/components/webapps/browser/android/java/src/org/chromium/components/webapps/TwaInstallerTest.java`:
   Verifies success and cancellation result observer callbacks inside existing
   install tests ([CL 8799234](https://crrev.com/c/8799234)).
3. `/chrome/android/javatests/src/org/chromium/chrome/browser/webapps/TwaInstallerIntegrationTest.java`:
   Hosts hermetic and real-OS E2E tests on Android 17+
   ([CL 8799234](https://crrev.com/c/8799234)).
4. `/components/webapps/browser/android/add_to_homescreen_coordinator.h` and
   `/components/webapps/browser/android/add_to_homescreen_coordinator.cc`: Uses
   `WeakDocumentPtr` with `rfh->IsActive()` and checks `ShowForAppBanner`
   preconditions. Also applies the `Create shortcut` override early and holds
   `ScopedJavaLocalRef<jobject>` across `onFlowCompleted`
   ([CL 8810696](https://crrev.com/c/8810696)).
5. [`AddToHomescreenInstallTest.java`](/chrome/android/javatests/src/org/chromium/chrome/browser/webapps/AddToHomescreenInstallTest.java):
   Adds six batched tests covering app-menu TWA install, tab close, navigation,
   and app-banner accept, cancel, and failure flows
   ([CL 8810696](https://crrev.com/c/8810696)).
6. [`AddToHomescreenAddShortcutTest.java`](/chrome/android/javatests/src/org/chromium/chrome/browser/webapps/AddToHomescreenAddShortcutTest.java):
   Adds `testAddShortcutWithAutoMintedTwaEnabledDoesNotCrash` to verify shortcut
   creation when auto-minted TWA is active
   ([CL 8810696](https://crrev.com/c/8810696)).
7. `/components/webapps/docs/android_testing_guide.md`: Updates the
   **Auto-Minted TWAs** entry ([CL 8799234](https://crrev.com/c/8799234)).

## 9. Future Work & Technical Debt

1. **Manifest Capability E2E Expansion:** Await the updated WebApp Mainline
   module for Android 17 in Chromium's AVD image. After that module rolls, add
   E2E tests for `file_handlers`, `share_target`, `manifest_id`,
   `display_override`, `launch_handler`, `shortcuts`, and `localhost`
   intent-filters.
2. **Capability Documentation Updates:** After the Android 17 AVD roll, update
   the
   [Android testing guide](/components/webapps/docs/android_testing_guide.md)
   with capability test patterns.
3. **Remove Residual DAL Overrides:** After the WebApp module supports
   `localhost` intent-filters, verify runtime asset links without command-line
   switches.

## 10. Implementation Retrospective

_(When `status` becomes `"implemented"`, record key architectural lessons and
differences from the initial design here.)_
