---
id: 2026-11-12-android-webapk-cuj-e2e
title: 'Design: Cross-UID WebAPK CUJ & Security E2E'
project: components/webapps
author: dmurph@chromium.org
status: implemented
date: '2026-11-12'
completion_date: '2026-11-13'
bug: b:578656916
---

<!--
**Agent Preamble:**
> **CRITICAL:** Before reading this design or writing any code, you MUST read
> the project's AGENTS.md (if it exists).
> Keep `id` and `date` set to the creation date. When `status` becomes
> `"implemented"`, add `completion_date: "YYYY-MM-DD"` to the frontmatter.

**Execution Plans:**
*   `../plans/2026-11-12-android-webapk-cuj-e2e-plan.md`
-->

## 1. Context and Goals

**Problem formulation:** Prior tests for Android WebAPKs launched Chrome
components from a single Linux UID (`org.chromium.chrome.tests`). Because the
caller and the browser shared one process space, the tests missed grant
boundaries in Android Binder. Specifically, single-UID tests hid
`checkUriPermission` checks, confused-deputy flaws, and background launch
limits. Furthermore, `WebApkIntegrationTest#testShare` remained disabled under
`crbug.com/40709668`. The test shell APK lacked multipart file upload
configurations, static shortcuts, and cross-package test infrastructure.

**Background:** Security reports (`b:578656916` and `b:577227466`) showed that
synthetic single-UID tests permit invalid URI access. Android 14 through Android
17 enforce Background Activity Launch (BAL) constraints. WebAPKs run on both
phone and Android Desktop form factors (`is_desktop_android = true`). Therefore,
`chrome_public_test_apk` requires authentic three-UID end-to-end tests across
all supported platforms. The sibling Chain 2B stack covers Client-App TWAs in
`2026-11-12-android-twa-cuj-e2e-design.md`. That sibling stack does not live on
`origin/main` yet.

**Goals:**

- Exercise authentic three-UID boundaries across Chrome, WebAPK shells, and
  third-party APKs without mocked JNI or origin overrides.
- Support multipart POST uploads for Web Share Target with text and file streams
  across distinct processes.
- Enforce security isolation against ungranted URIs, Chrome internal file
  providers, POSIX paths, and spoofed extras.
- Validate app shortcut launches with out-of-scope toolbar fallback and
  tab-reparent history cleanup.
- Eliminate 15 seconds of idle timeout waits during multipart share tests.

**Non-Goals:**

- Do not verify mint protocols for Google Play Store or release keys.
- Do not cover Client-App TWA features like Digital Asset Links or
  `launch_handler` modes.
- Do not contact remote networks or public DNS servers during test runs.

## 2. Proposed Architecture

The architecture organizes components across three distinct Linux UIDs to
enforce genuine Android process, Binder, and URI boundaries.

```mermaid
flowchart TD
    UID_C["UID C: ChromePublicTestSupport (org.chromium.chrome.tests.support)"]
    CP_C["TestCrossUidContentProvider (Non-exported, grantUriPermissions)"]
    ACT_C["TestCrossUidLaunchActivity (Foreground translucent trampoline)"]
    UID_B["UID B: JavatestsWebApk (org.chromium.webapk.test)"]
    ACT_B["ShareActivity0 / H2OTransparentLauncherActivity"]
    SPLASH_B["SplashActivity"]
    UID_A["UID A: Chrome Under Test (org.chromium.chrome.tests)"]
    LAUNCH_A["WebappLauncherActivity"]
    WEBAPK_A["SameTaskWebApkActivity / WebappActivity"]

    UID_C --- CP_C
    UID_C --- ACT_C
    UID_B --- ACT_B
    UID_B --- SPLASH_B
    UID_A --- LAUNCH_A
    UID_A --- WEBAPK_A

    ACT_C -- "ACTION_SEND + ClipData read grant" --> ACT_B
    ACT_B -- "context.grantUriPermission(hostBrowser, uri, FLAG_GRANT_READ_URI_PERMISSION)" --> LAUNCH_A
    ACT_B -- "H2OLauncher forwards ClipData + read grant" --> SPLASH_B
    SPLASH_B -- "ACTION_START_WEBAPP" --> LAUNCH_A
    LAUNCH_A -- "Filter extras + stash verified ShareData" --> WEBAPK_A
    WEBAPK_A -- "ContentResolver.openInputStream" --> CP_C
```

### Three-UID WebAPK Topology

1. **UID A (`org.chromium.chrome.tests`):** Hosts the browser runtime under
   test. `ChromeLauncherActivity`, `WebappLauncherActivity`, and
   `SameTaskWebApkActivity` process new intents. This package also runs an
   `EmbeddedTestServer` HTTPS instance.
2. **UID B (`org.chromium.webapk.test`):** Hosts `JavatestsWebApk.apk` scoped to
   `pwa-directory.appspot.com`. The shell package exposes
   `H2OTransparentLauncherActivity`, `SplashActivity`, and `ShareActivity0`. Its
   manifest delta adds static `shortcut_1` and multipart file upload rules.
3. **UID C (`org.chromium.chrome.tests.support`):** Hosts
   `ChromePublicTestSupport.apk`. It provides `TestCrossUidContentProvider` and
   `TestCrossUidLaunchActivity` to stage files and initiate cross-process
   launches.

### Platforms Affected

- [ ] Windows
- [ ] Mac
- [ ] Linux
- [ ] ChromeOS
- *Android Form Factors:*
  - [x] Android (Smartphones/Tablets and Android Desktop)
  - [x] Chrome Custom Tabs (CCT)
  - [ ] Android WebView
- [ ] iOS

### Process & Thread Model

The JUnit test runner and Chrome browser execute in UID A. The WebAPK shell runs
in UID B. The test support package runs in UID C. All cross-UID intents cross OS
process boundaries via Binder IPC. `TestCrossUidLaunchActivity` executes on the
UID C UI thread. It sets `FLAG_ACTIVITY_NEW_TASK` and finishes immediately.

### Data Models & Schemas

`TestCrossUidContentProvider` stages payloads as cache-directory files under
`getCacheDir()/shared`, alongside MIME types and display names keyed by UUID
strings. It rejects non-`"r"` modes and opens files with
`ParcelFileDescriptor.MODE_READ_ONLY` to enforce read-only access. Method
`stageFile` assigns a random UUID filename and returns a content URI. The
provider also exposes a `"reset"` control method to revoke grants and delete
staged files. Production persistent schemas and preferences remain unchanged.

### API Surface & Mojo Interfaces

This architecture introduces zero new Mojo interfaces. Production changes alter
`WebApkIntentDataProviderFactory.parseShortcutItems` to add null-namespace
lookups. Test helpers interact through standard Android `Intent` extras and
`ContentResolver.call` invocations.

## 3. Alternatives Considered

1. **Single-UID Synthetic Tests:** A single process inside UID A avoids helper
   APKs. However, Android grants an application unrestricted access to its own
   URIs. This hides confused-deputy bugs and skips Android 14 to 17 BAL
   validation. We rejected this alternative.
2. **Foreground Shell Commands (`am start`):** Shell commands bypass BAL rules.
   However, shell commands execute outside app sandbox contexts and differ
   across bot configurations. We rejected this alternative.
3. **Shared Helper APK with Client-App TWAs:** A shared helper APK across
   WebAPKs and TWAs created merge conflicts across parallel branches.
   `JavatestsTwaThirdParty.apk` lives on the sibling Chain 2B stack rather than
   on `origin/main`. We chose `ChromePublicTestSupport.apk` for initial branches
   and plan future post-merge consolidation.

## 4. Core Principle Considerations

### Speed & Efficiency

- **Main Thread Impact:** Null-namespace fallback lookups run only during WebAPK
  shortcut parse operations. Startup performance experiences no measurable
  change.
- **Startup & Critical Paths:** The changes introduce zero additional tasks to
  the browser startup path.
- **Memory Footprint:** The memory footprint is small (\<=100K). Test helper
  classes store minimal ephemeral payloads.
- **Binary Size:** Production code adds minimal XML fallback logic. Test APKs do
  not ship in production Chrome builds.
- **Idle Timeout Optimization:**
  `@Features.EnableFeatures("ShareTargetWaitForServiceWorker:timeout/50ms")` on
  the three share tests cuts the idle timeout parameter for
  ShareTargetWaitForServiceWorker from 5 seconds to 50 milliseconds per test.
  This eliminates 15 seconds of test runtime across three POST share test
  methods.

### Security

- **Threat Model:** Malicious applications attempt to induce Chrome into
  unauthorized file access or chromeless navigation via malicious intents.
- **Cross-UID URI Grant Architecture:** UID B (`ShareActivity0` or
  `H2OTransparentLauncherActivity`) calls `context.grantUriPermission` with
  `FLAG_GRANT_READ_URI_PERMISSION` for UID A (`org.chromium.chrome.tests`).
  `H2OLauncher.copyIntentExtrasAndLaunch` forwards `ClipData` with a read grant
  to `SplashActivity` inside UID B.
- **Launch Dispatch and Verification:** Bound WebAPK launches
  (`ACTION_START_WEBAPP`) enter `WebappLauncherActivity`. Do not conflate
  `WebappLauncherActivity` with `LaunchIntentDispatcher`, which handles CCT and
  TWAs. `WebappLauncherActivity` strips spoofed
  `EXTRA_VERIFIED_SHARE_DATA_TOKEN` extras and calls
  `WebAppLaunchHandler.copyShareDataPermissionsForWebApk` to check the read
  permission of UID B via `ComponentCaller` or `webApkUid`. It then stashes
  verified `ShareData`.
- **URI Verification and Navigation Semantics:** Chrome strips unauthorized and
  invalid URIs from `ShareData.uris`. This includes ungranted URIs,
  `0@authority` prefixes, internal `FileProvider` paths, and `file:` schemes.
  Therefore, zero unauthorized file bytes enter the POST request body while POST
  navigation completes cleanly without crash or failure.
- **Warm-Start Share Dispatch Architecture:** Cold WebAPK shares route from
  `ShareActivity0` through `SplashActivity` (`singleTask`) into
  `WebappLauncherActivity`, which starts `SameTaskWebApkActivity`. On warm
  starts with an open `SameTaskWebApkActivity`, a second cross-UID share intent
  to `ShareActivity0` re-launches `SplashActivity`. Because `SplashActivity`
  declares `singleTask`, the platform clears activities above it in the task
  stack. Direct `ACTION_START_WEBAPP` intents pass `CLEAR_TOP` to reuse
  `SameTaskWebApkActivity` via `onNewIntent` and deliver share payloads to
  `TwaSharingController`.
- **Rule of Two & Attack Surface:** Cross-process intent deserialization and URI
  checks run in memory-safe Java in the browser process. Test components parse
  no untrusted C++ data and add zero IPC surfaces.

### Stability & Simplicity

`TestCrossUidLaunchActivity` handles orientation changes and multi-window
re-layouts via 15 `android:configChanges` flags. The `savedInstanceState`
boolean key `KEY_LAUNCHED` prevents duplicate launches on Android Desktop
freeform environments.

## 5. Privacy, Enterprise & A11y

### Privacy

- N/A: This test framework collects no user data and introduces no telemetry.

### Enterprise

- N/A: Test infrastructure introduces zero enterprise policies or controls.

### Accessibility (A11y)

- N/A: Translucent trampolines present zero persistent UI elements to users.

## 6. Metrics & Rollout Plan

### Success & Regression Metrics

Success requires green test outcomes across phone and desktop test targets:

1. `ci/android-17-x64-rel` passes all nine `WebApkIntegrationTest` methods.
   Method `testCrossUidMultipartShareTextAndFile` replaces legacy
   `@DisabledTest` `testShare` (`crbug.com/40709668`). The phone test target
   retains nine total methods.
2. `ci/android-desktop-x64-rel-17-tests` passes eight active test methods.

### Rollout & Finch

N/A: This project provides test harnesses and bug fixes without Finch
experiments.

## 7. Testing Plan

The tests build via `chrome_public_test_apk` and run through
`tools/autotest.py`. The suite runs on phone and Android Desktop emulators:

1. `tools/autotest.py -C out/Default --run-all chrome/android/javatests/src/org/chromium/chrome/browser/webapps/WebApkIntegrationTest.java`

`WebApkIntegrationTest` configures `EmbeddedTestServer` with HTTPS support.
Tests override WebAPK signature checks via
`WebApkValidator.setDisableValidationForTesting(true)` because test APKs use
local debug keys.

## 8. Detailed Implementation Breakdown

### Subsystems and Modified Files

1. **`chrome/android/webapk/shell_apk/BUILD.gn`:** This file runs
   `res/xml/shortcuts.xml` through `mustache_pass`. It forwards
   `delta_config_file` and passes `manifest_package` from
   `invoker.apk_package_name` in `extra_variables`. The `_resources` target uses
   `resource_overlay = true` to override `shortcuts.xml` over
   `_static_resources`. Because `prepare_resources.py` requires all files under
   `res/` in `sources`, `_static_resources` keeps `res/xml/shortcuts.xml`. This
   design avoids a move to `res_template/` and a shell APK version bump under
   `chrome/android/webapk/PRESUBMIT.py`.
2. **`WebApkIntentDataProviderFactory.java`:** This file adds helper methods
   `getShortcutAttributeResourceValue` and `getShortcutAttributeValue`. These
   methods query the `android:` namespace first. When
   `aapt2 --no-xml-namespaces` strips identifiers, the helpers retry with a null
   namespace.
3. **`javatest_manifest_config_delta.json`:** This file enables multipart file
   share targets on `ShareActivity0` and adds static `shortcut_1`.
4. **`chrome/test/android/chrome_public_test_support/BUILD.gn` and helpers:**
   `TestCrossUidContentProvider.java` and `TestCrossUidLaunchActivity.java` live
   in sibling directory `chrome/test/android/test_cross_uid/`, matching
   `test_trusted_web_activity/`.
   `chrome/test/android/chrome_public_test_support/BUILD.gn` depends on
   `//chrome/test/android/test_cross_uid:test_cross_uid_java`.
   `AndroidManifest.xml` registers the components with a translucent theme,
   `grantUriPermissions`, and configuration change guards.
5. **`WebApkIntegrationTest.java`:** This file adds comprehensive end-to-end
   tests for cross-UID multipart uploads, shortcut dispatch, history cleanup,
   and security rejection boundaries. Method
   `testCrossUidMultipartShareTextAndFile` replaces legacy `@DisabledTest`
   `testShare` (`crbug.com/40709668`). The test suite maintains nine total
   methods on phone and eight active methods on desktop.
6. **`components/webapps/docs/android_testing_guide.md`:** This file updates the
   section `Coverage and Limitations by App Type` under
   `Instrumentation Tests (Java/JUnit4)` in
   [the Android testing guide](/components/webapps/docs/android_testing_guide.md).
   The update documents authentic three-UID test capabilities for WebAPKs.

### Non-Obvious Implementation Gotchas

1. **AAPT2 Namespace Removal:** Chromium resource scripts pass
   `--no-xml-namespaces` to `aapt2`. As a result, XML attribute lookups with
   explicit Android namespace URIs return default values. Attribute resolution
   requires null namespace retries.
2. **Android BAL Restrictions:** Android 14 through Android 17 block background
   activity launches from `ContentProvider` calls. An exported translucent
   trampoline activity brings the helper process to the foreground before intent
   dispatch.
3. **Desktop Freeform Relaunch:** Freeform window managers trigger
   `relaunchActivityLocked` upon initial layout. When `KEY_LAUNCHED` exists in
   `savedInstanceState`, trampolines must ignore duplicate launches.
4. **Automatic ClipData Migration:** When an intent lacks `ClipData`, Android
   migrates `EXTRA_STREAM` into new `ClipData` instances. Negative tests must
   attach empty plain-text `ClipData` items to suppress automatic OS URI
   permissions.
5. **User ID Authority Prefix:** The Android framework extracts user prefixes
   via integer parse calls. Tests that verify cross-user rejection must
   construct explicit numeric prefixes like `0@` rather than alphabetic strings.

## 9. Future Work & Technical Debt

1. `JavatestsTwaThirdParty.apk` lives on the sibling Chain 2B stack rather than
   on `origin/main`. After both stacks land, consolidate its UID C helper
   components into `ChromePublicTestSupport.apk`.
2. When Chromium adds test signature allowlists for local WebAPKs, replace
   `WebApkValidator.setDisableValidationForTesting(true)`.

## 10. Implementation Retrospective

Three-UID tests in `WebApkIntegrationTest` verify real Binder URI grants and
shortcut XML attribute parsing without mocked JNI. Because test APKs use local
debug keys, `WebApkIntegrationTest` still calls
`WebApkValidator.setDisableValidationForTesting(true)`. `prepare_resources.py`
requires all files under `res/` to appear in `sources`. Therefore,
`_static_resources` keeps `res/xml/shortcuts.xml` while `_resources` overrides
it with `mustache_pass` output via `resource_overlay = true`. This keeps the
file out of `res_template/` and avoids a shell APK version bump under
`chrome/android/webapk/PRESUBMIT.py`. Foreground translucent trampolines satisfy
Android 14+ background launch rules across phone and desktop window modes.
