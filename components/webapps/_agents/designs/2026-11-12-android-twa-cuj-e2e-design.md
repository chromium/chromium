---
id: 2026-11-12-android-twa-cuj-e2e
title: 'Design: Cross-UID Client-App TWA CUJ and Security E2E Tests'
project: components/webapps
author: dmurph@chromium.org
status: implemented
date: '2026-11-12'
completion_date: '2026-12-11'
bug: b:578656916
---

<!--
**Agent Preamble:**
> **CRITICAL:** Before reading this design or writing any code, you MUST read
> the project's AGENTS.md (if it exists).
>
> Keep `id` and `date` set to the creation date. When `status` becomes
> `"implemented"`, add `completion_date: "YYYY-MM-DD"` to the frontmatter.

**Execution Plans:**
*   `../plans/2026-11-12-android-twa-cuj-e2e-plan.md`
-->

# Design: Cross-UID Client-App TWA CUJ and Security E2E Tests

## 1. Context and Goals

### Problem Formulation

Prior tests for Android Trusted Web Activities (TWAs) run from
`org.chromium.chrome.tests`. Therefore, `SessionParams.uid` equals
`Process.myUid()`. Those legacy tests mock JNI calls or inject in-memory
`ChromeOriginVerifier` overrides. Because the client shell and Chrome share one
Linux UID, tests miss cross-UID `ComponentCaller` checks and
`checkUriPermission` boundaries. Single-UID launches also miss trampoline
completion races, task routes, and confused-deputy URI leaks.

### Background

Security reports (`b:556271579`, `b:578656916`, and `b:577227466`) show that
single-UID test doubles hide Android Binder and `ContentProvider` grant rules.
On Android 14 through Android 17, Background Activity Launch (BAL) rules also
block naive `ContentProvider` intent launches. Chrome ships Client-App TWA
support on both Android phones and Android Desktop
(`is_desktop_android = true`). Therefore, `chrome_public_test_apk` requires
authentic multi-UID end-to-end tests across both form factors.

### Goals

1. Exercise real three-UID boundaries across Chrome, client shells, and
   third-party APKs without mocked JNI or origin overrides.
2. Avoid BAL blocks on Android 14 to 17 via translucent trampoline activities
   rather than privileged shell exemptions.
3. Verify live HTTPS Digital Asset Links (DAL), delegation IPC, four display
   modes, `launch_handler`, File Handling, Web Share Target, and attack
   rejections.
4. Keep the Client-App TWA stack completely independent from the WebAPK stack
   (`2026-11-12-android-webapk-cuj-e2e-design.md`) so both stacks land in any
   order.
5. Run every test reliably on both Android phone and Android Desktop targets.

### Non-Goals

1. We do not test Google Play Store installation or release keys for production
   Google APKs.
2. We do not duplicate WebAPK-specific features (such as static `shortcuts.xml`
   entries or tab handoff) inside `TwaCujIntegrationTest.java`.
3. We do not contact public DNS servers or remote internet hosts during test
   runs.

## 2. Proposed Architecture

The test architecture separates responsibilities across three distinct Linux
UIDs on Android in `chrome_public_test_apk`. Each test launch crosses real OS
process, Binder, and URI permission boundaries into Chrome.

```mermaid
flowchart TD
    UID_C["UID C: Third-Party Originators (org.chromium.twa.thirdparty)"]
    CP_C["Non-exported TestThirdPartyProvider (grantUriPermissions=true)"]
    TRAMP_C["Exported TestThirdPartyShareActivity (Grants transient ClipData URIs, calls finish)"]
    UID_B["UID B: TWA Client Shell (org.chromium.twa.test)"]
    LAUNCHER_B["TestTwaLauncherActivity (Binds to org.chromium.chrome.tests, manages sessions)"]
    SVC_B["TestTwaDelegationService (TrustedWebActivityService IPC)"]
    UID_A["UID A: Chrome Browser Under Test (org.chromium.chrome.tests)"]
    DISPATCH_A["LaunchIntentDispatcher and WebAppLaunchHandler (Strips EXTRA_VERIFIED_*, verifies ComponentCaller / UID)"]
    ACT_A["CustomTabActivity (Live HTTPS DAL check, Blink launchQueue, POST share)"]

    UID_C --- CP_C
    UID_C --- TRAMP_C
    UID_B --- LAUNCHER_B
    UID_B --- SVC_B
    UID_A --- DISPATCH_A
    UID_A --- ACT_A

    TRAMP_C -- "ACTION_SEND / ACTION_VIEW + ClipData grant" --> LAUNCHER_B
    LAUNCHER_B -- "CustomTabsSession + TWA Intent" --> DISPATCH_A
    DISPATCH_A -- "Verified extras + WebContents" --> ACT_A
    ACT_A -- "ContentResolver.openInputStream / writable" --> CP_C
    ACT_A -- "TrustedWebActivityService Binder IPC" --> SVC_B
```

### Three-UID Topology

1. **UID A — Chrome (`org.chromium.chrome.tests`):** This package runs the
   instrumented Chrome browser under test.
   [`LaunchIntentDispatcher`](/chrome/android/java/src/org/chromium/chrome/browser/LaunchIntentDispatcher.java),
   [`WebAppLaunchHandler`](/chrome/android/java/src/org/chromium/chrome/browser/customtabs/content/WebAppLaunchHandler.java),
   and `CustomTabActivity` enforce caller identity, URI permissions, and DAL
   checks. In addition, UID A hosts `ConcurrentHttpsTestServer.java`. The test
   class `TwaCujIntegrationTest` wraps its `RuleChain` with
   `MockCertVerifierRuleAndroid(0 /* net::OK */)` alongside
   `ContentSwitches.HOST_RESOLVER_RULES=MAP * 127.0.0.1`. Because `ok_cert.pem`
   (`CN=Test Root CA`) lists only `IP Address:127.0.0.1` in its SAN,
   `NetworkService` requires `MockCertVerifierRuleAndroid` to trust TLS on
   `twa-test.example.com:<port>`.

2. **UID B — The TWA Client App (`org.chromium.twa.test`):** This package runs
   the client shell APK `JavatestsTwa.apk`. `TestTwaLauncherActivity.java` binds
   exclusively to `org.chromium.chrome.tests` via
   `CustomTabsClient.bindCustomTabsServicePreservePriority`. On cold start, it
   waits for a service connection before it launches and calls `finish()`. It
   also adds `FLAG_ACTIVITY_NEW_TASK` on `MULTIPLE_TASK` launches.
   `JavatestsTwa.apk` exposes `TestTwaDelegationService.java` and
   `TestTwaControlProvider.java`.

   `JavatestsTwa.apk` also declares a path-scoped `<intent-filter>` on
   `springboard.twa-test.example.com`
   (`android:pathPrefix="/will-never-match"`). This filter supports tests for
   origin-verified Digital Asset Links with manifest path exclusions on
   springboard TWAs.

3. **UID C — A Third-Party App (`org.chromium.twa.thirdparty`):** This package
   runs the third-party file and share originator
   (`JavatestsTwaThirdParty.apk`). The helper APK owns the non-exported
   `TestThirdPartyProvider.java` with `grantUriPermissions="true"` and the
   translucent `TestThirdPartyShareActivity.java`.

### Non-Redundant Capability Split

1. **WebAPK Coverage:** WebAPK tests cover browser trampolines, WebAPK service
   IPC, static shortcuts, install flows, and tab handoff.
2. **Client-App TWA Coverage:** Client-App TWA tests cover live HTTPS DAL
   checks, `TrustedWebActivityService` IPC, and four display modes
   (`standalone`, `minimal-ui`, `immersive`, and `window-controls-overlay`).
   Tests also verify `launch_handler` modes, `launchQueue` suppression on opaque
   origins under CSP `sandbox`, `data:` top-level navigation toolbar fallback
   (`b:544328873`), and out-of-scope toolbar fallback. Security tests verify
   three-UID `FileSystemWritableFileStream` permissions, multipart POST shares,
   denied-grant filters, unexported component isolation, file-scheme rejection,
   and `EXTRA_VERIFIED_*` extra strips.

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

1. The instrumentation test runner executes in UID A across the JUnit
   instrumentation thread and the Chrome UI thread.
2. Helper APKs execute in separate Linux UIDs and OS processes
   (`org.chromium.twa.test` and `org.chromium.twa.thirdparty`).
3. Foreground trampoline activities launch on their own UI thread, send intents
   with `Intent.FLAG_ACTIVITY_NEW_TASK`, and call `finish()` immediately.
4. Tests configure helpers and read telemetry over synchronous
   `ContentResolver.call()` Binder IPC (`TestTwaControlProvider.java`).
5. `ConcurrentHttpsTestServer.java` uses daemon worker threads to record
   `mLastRequests` before `writeResponse` flushes to avoid race conditions.

### Data Models & Schemas

1. `TestTwaControlProvider.java` stores bootstrap URLs, optional `ShareTarget`
   bundles, configurable default `KEY_CLIENT_MODE` (`"client_mode"`, which
   defaults to `LaunchHandlerClientMode.AUTO`), a cached `CustomTabsClient`, and
   `CustomTabsSession` maps. It tracks dynamic session IDs from 1000, launch
   telemetry, and delegation command counters.
2. `TestThirdPartyProvider.java` manages private files under
   `files/provider_files`. `TestThirdPartyShareActivity.java` populates test
   files through `TestThirdPartyProvider.seedFile` before intent dispatch.
3. Production code adds zero persistent storage schemas or preference keys.

### API Surface & Mojo Interfaces

1. This design introduces zero `.mojom` interface changes.
2. Production code paths under test reside in `chrome/android/`.
3. Test helper APKs expose test-only intent extras
   (`org.chromium.twa.test.EXTRA_*`, `org.chromium.twa.thirdparty.EXTRA_*`),
   while `TestTwaControlProvider.java` exposes `ContentProvider.call` methods
   (`configure`, `reset`, `get_state`) and `TestThirdPartyShareActivity.java`
   seeds files via `TestThirdPartyProvider.seedFile`.

## 3. Alternatives Considered

1. **Single-UID tests with mocked JNI and `ChromeOriginVerifier` overrides:**
   This approach runs fast in one process. However, it skips real
   `ComponentCaller` checks, `checkUriPermission` calls, task routes, and BAL
   rules. We rejected this option because end-to-end CUJ and security validation
   require real boundaries.
2. **`ContentProvider.call()` launches with shell BAL exemptions:** This
   approach avoids trampoline `Activity` classes. However, it depends on
   elevated shell test flags that differ across Android 17 phone and Android
   Desktop bots. We rejected this option because translucent foreground
   trampolines avoid elevated flags.
3. **Two-UID TWA model where `JavatestsTwa.apk` owns the test
   `ContentProvider`:** Android automatically grants every app full read and
   write access to its own `ContentProvider`. Therefore, a two-UID setup can
   never verify that UID B holds read-only permission (`canWrite == false`). We
   rejected this option because a three-UID topology isolates read and write
   permissions.
4. **Launch TWAs via `TwaProviderPicker`:** `TwaProviderPicker` selects among
   installed browsers by priority and can send intents to pre-installed
   `com.android.chrome` instead of `org.chromium.chrome.tests`. We rejected this
   option because direct `bindCustomTabsServicePreservePriority` calls target
   `org.chromium.chrome.tests` reliably.
5. **Reuse `ChromePublicTestSupport.apk` for the TWA UID C helpers:** Helper
   additions to `ChromePublicTestSupport.apk` create file conflicts with the
   WebAPK stack. The TWA stack defines `JavatestsTwaThirdParty.apk`
   (`org.chromium.twa.thirdparty`) so both stacks stay file-disjoint and land in
   any order.
6. **Out-of-process `EmbeddedTestServer` for TWA DAL and share tests:**
   `EmbeddedTestServer` serves static files out of process through
   `IEmbeddedTestServerImpl`. It cannot serve dynamic SHA-256 `assetlinks.json`
   files, check `Host:` headers, or inspect multipart POST bodies in Java. We
   rejected this option in favor of `ConcurrentHttpsTestServer.java`.

## 4. Core Principle Considerations

### Speed & Efficiency

- **Main Thread Impact:** Test infrastructure adds zero production code on main
  threads.
- **Test Batch Structure:** `TwaCujIntegrationTest.java` sets
  `@Batch(Batch.PER_CLASS)` to reuse one Chrome process across all six tests.
- **Memory & Binary Size:** Helper APKs stay pure Java with minimal AndroidX
  Browser dependencies and add zero native binaries to `chrome_public_apk`.
- **Fast Share Target Flag:** Test execution adds the command-line switch
  `"enable-features=ShareTargetWaitForServiceWorker:timeout/50ms"`. This switch
  eliminates 25 s of idle Service Worker timeout across the five POST share
  launches.

### Security

- **Threat Model:** Untrusted third-party apps (UID C and UID B) try to coerce
  Chrome (UID A) into file disclosure or chromeless unverified navigation.
  Attack payloads use ungranted `ContentProvider` URIs, Chrome internal
  `FileProvider` URIs, POSIX file-scheme URIs, and spoofed verified extras.
- **Real Enforcement Path:**
  [`LaunchIntentDispatcher`](/chrome/android/java/src/org/chromium/chrome/browser/LaunchIntentDispatcher.java)
  strips external `EXTRA_VERIFIED_*` bundles before launch.
  `WebAppLaunchHandler` then checks URI grants via
  `ComponentCaller.checkContentUriPermission` on Android 15+ and a
  `checkUriPermission` fallback.
- **Spoofed Extra Verification:** Tests execute five cold and warm spoofed-extra
  launches across three categories:
  1. **Spoofed File Handling data:** Tests launch cold and warm intents with a
     Chrome-readable `spoofUidCUri` inside spoofed
     `EXTRA_VERIFIED_FILE_HANDLING_DATA`. Tests assert that
     `window.__files.length == 0`.
  2. **Spoofed write grant:** Tests launch via UID C to UID B with a read-only
     UID C file and spoofed `EXTRA_VERIFIED_FILE_CAN_WRITE = {true}`. Tests
     assert that read succeeds and `createWritable()` rejects.
  3. **Spoofed share data:** Tests launch cold and warm POST shares with
     ungranted `uris` and spoofed Chrome-readable `EXTRA_VERIFIED_SHARE_DATA`.
     Tests assert zero unauthorized bytes in the POST body.
- **Host-Scoped AssetLinks & State Isolation:** Under
  `HOST_RESOLVER_RULES=MAP * 127.0.0.1`, `ConcurrentHttpsTestServer.java` scopes
  `/.well-known/assetlinks.json` to `Host: twa-test.example.com` and returns
  `404` for other hosts. In `tearDown()`, tests reset `ChromeOriginVerifier`,
  call `InstalledWebappDataRegister.removePackage(TWA_PACKAGE)`, and reset
  `InstalledWebappPermissionStore`.
- **Isolation Guards:** `TestThirdPartyProvider.java` sets
  `android:exported="false"` and `android:grantUriPermissions="true"`. By
  contrast, `TestTwaControlProvider.java` uses `android:exported="true"`
  strictly inside the `testonly = true` helper APK for cross-UID test control.
  Chrome reads or writes UID C files only when UID C grants transient `ClipData`
  permissions to UID B for forward dispatch.

### Stability & Simplicity

- `TestTwaLauncherActivity.java` synchronizes `CustomTabsServiceConnection`
  callbacks under `sBindLock` and removes `mPendingLaunchCallback` inside
  `onDestroy()`. This prevents stale callbacks across Activity restarts.
- `@Before` and `@After` methods invoke `reset` on helper control providers and
  close active `CustomTabActivity` instances. This keeps
  `@Batch(Batch.PER_CLASS)` methods isolated.

## 5. Privacy, Enterprise & A11y

### Privacy

- N/A: This work adds test APKs and instrumentation suites without user data
  collection or Incognito changes.

### Enterprise

- N/A: These test harnesses introduce zero enterprise policies or administrative
  changes.

### Accessibility (A11y)

- N/A: Helper trampoline activities use `Theme.Translucent.NoTitleBar`, finish
  immediately after `startActivity()`, and present zero interactive UI controls.

## 6. Metrics & Rollout Plan

### Success & Regression Metrics

- Success requires 100 percent pass rates for all six `TwaCujIntegrationTest`
  tests on both phone (`ci/android-17-x64-rel`) and desktop
  (`ci/android-desktop-x64-rel-17-tests`) builders.
- `TwaCujIntegrationTest` sets
  `@ImportantFormFactors(DeviceFormFactor.DESKTOP)`. Therefore, the suite runs
  on default Android Desktop CQ (`chrome_public_test_apk_desktop` on
  `try/android-desktop-x64-rel`), Phone, and Android 17 Desktop CI.

### Rollout & Finch

- N/A: Test infrastructure and helper APKs deploy directly without a
  `base::Feature` guard or Finch experiment.

## 7. Testing Plan

1. **Build Targets:** `chrome_public_test_apk` builds `javatests_twa_apk` and
   `javatests_twa_thirdparty_apk` via `additional_apks` in
   [`chrome/android/BUILD.gn`](/chrome/android/BUILD.gn).
2. **TWA Suite:** Developers run
   `tools/autotest.py -C out/Default --run-all chrome/android/javatests/src/org/chromium/chrome/browser/browserservices/TwaCujIntegrationTest.java`
   for phone and desktop builds.
3. **Server Architecture & TLS Verification:** `TwaCujIntegrationTest.java` uses
   `ConcurrentHttpsTestServer.java` with live `ok_cert.pem` TLS.
   `ContentSwitches.HOST_RESOLVER_RULES=MAP * 127.0.0.1` maps hostnames to
   loopback while `ConcurrentHttpsTestServer.java` checks
   `Host: twa-test.example.com` and returns `404` for other hosts. The test
   class wraps its `RuleChain` with
   `MockCertVerifierRuleAndroid(0 /* net::OK */)` so `NetworkService` trusts the
   certificate for `twa-test.example.com`. In `tearDown()`, tests clear
   `ChromeOriginVerifier`, `InstalledWebappDataRegister`, and
   `InstalledWebappPermissionStore`. In addition, tests compute SHA-256
   fingerprints to serve live `/.well-known/assetlinks.json` responses.

## 8. Detailed Implementation Breakdown

### TWA Client and Third-Party APKs

1. **Build Definitions:** The build file
   `chrome/test/android/javatests_twa/BUILD.gn` defines `javatests_twa_apk`
   (`JavatestsTwa.apk`, `org.chromium.twa.test`) and
   `javatests_twa_thirdparty_apk` (`JavatestsTwaThirdParty.apk`,
   `org.chromium.twa.thirdparty`). Both targets register in `additional_apks` of
   [`chrome/android/BUILD.gn`](/chrome/android/BUILD.gn). The directory also
   defines `OWNERS` and `DIR_METADATA` under
   `chrome/test/android/javatests_twa/`.
2. **Client Launcher, Control Provider & Delegation:**
   `TestTwaLauncherActivity.java` and `TestTwaControlProvider.java` bind
   directly to `org.chromium.chrome.tests`, resolve session IDs, build TWA
   intents, and attach `ClipData`. `TestTwaDelegationService.java` loads an
   in-memory `TokenStore` for `org.chromium.chrome.tests` and echoes `echo`
   extra commands.
3. **Third-Party Provider & Trampoline:** `TestThirdPartyProvider.java` and
   `TestThirdPartyShareActivity.java` stage readable and writable files in
   `org.chromium.twa.thirdparty.provider`. `TestThirdPartyShareActivity.java`
   forwards intents to `TestTwaLauncherActivity.java` with configurable read and
   write `ClipData` grants.
4. **TWA E2E Suite & Guide:** `TwaCujIntegrationTest.java` implements six
   `@LargeTest` cases for DAL, display modes, IPC, `launch_handler`, File
   Handling, POST share, and spoofed extras. The milestone stack also updates
   the [Android test guide](/components/webapps/docs/android_testing_guide.md).

### Non-Obvious Implementation Details & Verified Gotchas

01. **Collision-Free Test Hostname (`twa-test.example.com`):** A dedicated
    `twa-test.example.com` host filter in `AndroidManifest.xml` replaces
    `127.0.0.1` and `www.example.com`. That change avoids PackageManager
    collisions on Android 10 and 11 with `EmbeddedTestServer` HTTPS tests and
    `ActivityWithDeepLink`.
02. **Android 14 to 17 BAL Restriction on `ContentProvider` Calls:** A
    `startActivity` call inside an uninstrumented helper
    `ContentProvider.call()` fails with OS BAL enforcement. Both helper UIDs
    therefore launch exported `Theme.Translucent.NoTitleBar` activities from the
    instrumented test process so the helper acquires foreground status.
03. **Freeform Trampoline Relaunch:** On Android Desktop
    (`is_desktop_android = true`), freeform window placement updates new
    translucent trampoline activities (`TestTwaLauncherActivity.java` and
    `TestThirdPartyShareActivity.java`). This placement triggers
    `relaunchActivityLocked` and invokes `onCreate` twice. All 15
    `android:configChanges` flags plus the `KEY_LAUNCHED` and `KEY_FORWARDED`
    state guards prevent duplicate intent dispatch.
04. **Self-Owned `ContentProvider` Write Trap:** Android grants every app
    implicit read and write permission for URIs from its own `ContentProvider`.
    If tests stage File Handling files in UID C
    (`org.chromium.twa.thirdparty.provider`), UID B can hold read-only
    permission (`canWrite == false`).
05. **`Intent.migrateExtraStreamToClipData` Auto-Grant vs `ACTION_VIEW`:** On
    `ACTION_SEND`, Android migrates `EXTRA_STREAM` URIs into `ClipData`
    automatically when `intent.getClipData()` returns `null`. TWA negative share
    tests dispatch `Intent.ACTION_VIEW` with `EXTRA_SHARE_DATA_BUNDLE`.
06. **Numeric User-ID Prefix in `user@authority` URIs:**
    `ContentProvider.getUserIdFromAuthority` executes `Integer.parseInt` on text
    before `@`. Non-numeric strings like `user@` fail OS authority checks. By
    contrast,
    `(Process.myUid() / 100000) + "@org.chromium.chrome.tests.FileProvider"`
    (such as `0@...`) reaches user 0 unless Chrome strips userinfo first.
07. **Service Worker Wait on Cold-Start POST Share:** `PendingShareTargetPost`
    waits up to 5 s (`kShareTargetWaitForServiceWorkerTimeout`) on cold starts
    if the origin lacks a Service Worker. The command-line switch
    `"enable-features=ShareTargetWaitForServiceWorker:timeout/50ms"` reduces
    this idle wait to 50 ms.
08. **`NAVIGATE_NEW` Dynamic Session Allocation:** `WebAppLaunchHandler`
    redirects `LaunchHandlerClientMode.NAVIGATE_NEW` to `org.chromium.twa.test`
    with `Intent.FLAG_ACTIVITY_MULTIPLE_TASK` (without
    `EXTRA_FROM_TEST_HARNESS`). `TestTwaLauncherActivity.java` detects that flag
    and allocates a new dynamic `sessionId` (`>= 1000`). This ensures
    [`LaunchIntentDispatcher`](/chrome/android/java/src/org/chromium/chrome/browser/LaunchIntentDispatcher.java)
    creates a second `CustomTabActivity` task and does not reuse the active
    `SessionHandler`.
09. **Extracted `ConcurrentHttpsTestServer.java` vs Built-in Servers:**
    Out-of-process `EmbeddedTestServer` serves static files and cannot
    dynamically serve SHA-256 `assetlinks.json`, validate `Host:` headers, or
    inspect multipart bodies in Java. Meanwhile, `TestWebServer.startSsl()` in
    `WebServer.java` fails on split TLS records and accepts sockets
    single-threaded without `SO_TIMEOUT`. The extracted
    `ConcurrentHttpsTestServer.java` fixes both limitations and scales socket
    timeouts via `ScalableTimeout.scaleTimeout(5000)`.
10. **Rigor of Spoofed Extra Checks:** An empty `ShareTarget` or `ShareData`
    extra causes intent parsers to exit before
    `WebAppLaunchHandler.filterShareData`. Verified extra tests attach complete
    valid bundles to reach actual filter branches. Tests execute five
    spoofed-extra launches across three categories: file handling data, write
    grants, and share data.
11. **Loss of transient URI grants on warm starts and NAVIGATE_NEW:** On warm
    TWA launches (`SessionDataHolder.getInstance().getHandlerForIntent`),
    [`LaunchIntentDispatcher`](/chrome/android/java/src/org/chromium/chrome/browser/LaunchIntentDispatcher.java)
    calls `handler.handleIntent(forwardedIntent)` in-process and skips
    `startActivity`. Android then revokes transient `ClipData` URI grants when
    `ChromeLauncherActivity` finishes. Similarly,
    [`WebAppLaunchHandler.launchNewIntent`](/chrome/android/java/src/org/chromium/chrome/browser/customtabs/content/WebAppLaunchHandler.java)
    omits `ClipData` and URI grant flags when it redirects `NAVIGATE_NEW`
    intents.
12. **Background Task Eviction on Android Desktop:** On Android Desktop
    (`is_desktop_android = true`), a new freeform TWA launch through a
    trampoline triggers an OS window transition. Desktop window management on
    Android can evict an idle TWA task in the background during that transition.
    Therefore, multi-mode tests finish each prior TWA task sequentially before
    they start the next mode.

## 9. Future Work & Technical Debt

1. After the WebAPK and TWA CUJ stacks land, consolidate the UID C helper
   providers from `JavatestsTwaThirdParty.apk` into
   `ChromePublicTestSupport.apk`.
2. Add a test for GET Web Share Target to `TwaCujIntegrationTest.java` in a
   follow-up CL.
3. Before Chrome forwards cross-UID URI grants in `LaunchIntentDispatcher` or
   `WebAppLaunchHandler.launchNewIntent`, file a dedicated bug with a threat
   model.

## 10. Implementation Retrospective

1. **Shared rule and helper contracts:** Implementation extracted
   `TwaCujTestRule` from the initial single-file `TwaCujIntegrationTest` sketch,
   while `TwaTestContracts`, `TwaSessionClient`, and `TwaLaunchIntentBuilder`
   were split out of `TestTwaLauncherActivity` and `TestTwaControlProvider` in
   `javatests_twa/`.
2. **Suite split and Desktop `window.open` coverage:** Security tests moved into
   a dedicated `TwaCujSecurityIntegrationTest` suite split across four focused
   CLs (4a through 4d). Desktop `window.open` and springboard path-exclusion
   tests joined `TwaCujIntegrationTest` in
   [CL 6/N](https://crrev.com/c/8893073).
3. **Token-based verified-data checks:** Spoof tests adapted from raw
   `EXTRA_VERIFIED_*` bundles to single-use in-process `EXTRA_VERIFIED_*_TOKEN`
   verification after the [verified-data token CL](https://crrev.com/c/8895593).
4. **Cross-version and Desktop stability:** `ConcurrentHttpsTestServer`,
   data-less `ACTION_VIEW` and `ACTION_SEND` intent filters for Android 13+, and
   translucent trampoline relaunch guards stabilized the suites across Android
   13 through Android 17 and Desktop Android.
5. **Tracked follow-ups:** Code reviews surfaced three follow-ups tracked
   separately. Those cover cross-origin `blob:` navigation exit (independent of
   `data:` `ConnectionSecurityLevel.WARNING` fallback), a `CurrentPageVerifier`
   status audit for CSP-sandboxed pages, and Desktop `target="_blank"`
   `noopener` handling.
