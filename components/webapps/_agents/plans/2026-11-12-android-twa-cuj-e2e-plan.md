---
id: 2026-11-12-android-twa-cuj-e2e
title: 'Plan: Cross-UID Client-App TWA CUJ and Security E2E Tests'
project: components/webapps
author: dmurph@chromium.org
status: completed
date: '2026-11-12'
completion_date: '2026-12-11'
design_doc: ../designs/2026-11-12-android-twa-cuj-e2e-design.md
bug: b:578656916
---

<!--
**Agent Preamble:**

> Read the project's `AGENTS.md` (if present) before executing milestones.
> Run `git cl format` and `git cl presubmit -u --force` before completing
> each milestone. Pause for user confirmation between milestones on
> standalone plans, or proceed autonomously when running under
> `harness-project`.
> Keep `id` and `date` set to the creation date. When `status` becomes
> `"completed"`, add `completion_date: "YYYY-MM-DD"` to the frontmatter.
-->

# Execution Plan: Cross-UID Client-App TWA CUJ and Security E2E Tests

## 1. Purpose / Big Picture

This plan implements authentic three-UID CUJ and security tests for Android
Client-App TWAs in `chrome_public_test_apk`. Developers gain real cross-process
instrumentation coverage across Android phones and Android Desktop
(`is_desktop_android = true`). The test architecture avoids JNI mocks and
Digital Asset Links bypasses. `TwaCujIntegrationTest` sets
`@ImportantFormFactors(DeviceFormFactor.DESKTOP)`. Therefore, tests run on
default Android Desktop CQ (`chrome_public_test_apk_desktop` on
`try/android-desktop-x64-rel`), Phone, and Android 17 Desktop CI.

## 2. Context and Orientation

Prior instrumentation tests ran from Chrome's own UID
(`org.chromium.chrome.tests`), bypassed `ChromeOriginVerifier`, and skipped
cross-UID URI grant checks. This project builds an unmocked three-UID test
architecture across a dedicated five-CL stack.

1. **UID A — Chrome (`org.chromium.chrome.tests`):** This package runs Chrome
   under test
   ([`LaunchIntentDispatcher`](/chrome/android/java/src/org/chromium/chrome/browser/LaunchIntentDispatcher.java),
   `CustomTabActivity`, and
   [`WebAppLaunchHandler`](/chrome/android/java/src/org/chromium/chrome/browser/customtabs/content/WebAppLaunchHandler.java)).
   It also runs the extracted `ConcurrentHttpsTestServer.java`.
2. **UID B — The TWA Client App (`org.chromium.twa.test`):** This package runs
   the client shell APK `JavatestsTwa.apk`. `TestTwaLauncherActivity.java` binds
   deterministically to `org.chromium.chrome.tests` and tracks per-task
   `CustomTabsSession` IDs. `JavatestsTwa.apk` also declares a path-scoped
   `<intent-filter>` on `springboard.twa-test.example.com`
   (`android:pathPrefix="/will-never-match"`). This filter supports tests for
   origin-verified Digital Asset Links with manifest path exclusions on
   springboard TWAs.
3. **UID C — A Third-Party App (`org.chromium.twa.thirdparty`):** This package
   runs the third-party originator `JavatestsTwaThirdParty.apk` with the
   non-exported `TestThirdPartyProvider.java` and the translucent
   `TestThirdPartyShareActivity.java`.

Client-App TWA E2E tests and helper APKs live in
`chrome/test/android/javatests_twa/` and `TwaCujIntegrationTest.java`. This
stack remains completely independent from the WebAPK stack
(`2026-11-12-android-webapk-cuj-e2e-design.md`).

## 3. Progress

- [x] **Milestone 1: Add cross-UID TWA helper APKs [2/N]**
- [x] **Milestone 2: Add cross-UID TWA CUJ tests [3/N]**
- [x] **Milestone 3: Add cross-UID TWA security tests [4/N]**
- [x] **Milestone 4: Update test guide for cross-UID TWA E2E [5/N]**

## 4. Surprises & Discoveries

The Detailed Implementation Breakdown section of the
[design doc](../designs/2026-11-12-android-twa-cuj-e2e-design.md) details all 12
verified gotchas. Key insights include:

1. **Collision-free hostname:** The dedicated host `twa-test.example.com`
   replaces `127.0.0.1` and `www.example.com` to prevent collisions on Android
   10 and 11.
2. **Foreground trampolines:** Translucent trampoline activities satisfy BAL
   rules across Android 14 to 17 without elevated test shell exemptions.
3. **Freeform relaunch guards:** Desktop freeform window placement relaunches
   trampolines twice unless 15 config changes and state flags guard intent
   dispatch.
4. **Three-UID write isolation:** Android auto-grants write access to self-owned
   providers. To verify `canWrite == false`, tests stage files in UID C.
5. **Intent migration:** `ACTION_SEND` auto-migrates extras to `ClipData`.
   Negative share tests must dispatch `ACTION_VIEW` instead.
6. **TLS server and cert verifier:** `ConcurrentHttpsTestServer.java` resolves
   `TestWebServer` split-record bugs and pairs with
   `MockCertVerifierRuleAndroid(0 /* net::OK */)`.
7. **Transient grant drops:** Chrome drops transient URI grants on warm starts
   and `NAVIGATE_NEW` redirections. A future bug will address cross-UID grant
   preservation.

## 5. Decision Log

1. **2026-11-12:** Commit the dedicated TWA Design and Plan pair in `[1/N]`
   `twa-cuj-1-docs` off `origin/main`.
2. **2026-11-12:** Bind `TestTwaLauncherActivity.java` directly to
   `org.chromium.chrome.tests` via
   `CustomTabsClient.bindCustomTabsServicePreservePriority` instead of
   `TwaProviderPicker` so tests never launch pre-installed `com.android.chrome`.
3. **2026-11-12:** Stage files for TWA File Handling and Web Share Target in a
   separate third APK (`JavatestsTwaThirdParty.apk`, UID C). This isolates the
   TWA stack from `ChromePublicTestSupport.apk` and avoids self-owned write
   grants.
4. **2026-11-12:** When Chrome redirects `FLAG_ACTIVITY_MULTIPLE_TASK` without
   `EXTRA_FROM_TEST_HARNESS`, allocate dynamic session IDs from 1000 inside
   `TestTwaControlProvider.java`. This allows distinct `NAVIGATE_NEW`
   `CustomTabActivity` tasks.
5. **2026-11-12:** Use `twa-test.example.com` to replace `www.example.com` and
   `127.0.0.1` inside `AndroidManifest.xml` to prevent PackageManager collisions
   on Android 10 and 11.
6. **2026-11-12:** Split the four core CUJ tests and two security tests into
   distinct CLs (`[3/N]` and `[4/N]`) to optimize reviewability.
7. **2026-11-12:** After both WebAPK and TWA stacks land, consolidate UID C
   helper providers into `ChromePublicTestSupport.apk` in follow-up work.

## 6. Plan of Work (Milestones)

### Milestone 1: Add cross-UID TWA helper APKs [2/N]

- **Concrete Steps:**
  01. Create `javatests_twa_apk` and `javatests_twa_thirdparty_apk` in
      `chrome/test/android/javatests_twa/BUILD.gn`.
  02. Add `chrome/test/android/javatests_twa/OWNERS` and
      `chrome/test/android/javatests_twa/DIR_METADATA`.
  03. Implement
      `chrome/test/android/javatests_twa/src/org/chromium/twa/test/TestTwaLauncherActivity.java`.
  04. Implement
      `chrome/test/android/javatests_twa/src/org/chromium/twa/test/TestTwaControlProvider.java`
      (with configurable default `KEY_CLIENT_MODE = "client_mode"`).
  05. Implement
      `chrome/test/android/javatests_twa/src/org/chromium/twa/test/TestTwaDelegationService.java`.
  06. Implement `chrome/test/android/javatests_twa/AndroidManifest.xml` with
      `twa-test.example.com` and `springboard.twa-test.example.com`
      (`android:pathPrefix="/will-never-match"`) filters.
  07. Implement
      `chrome/test/android/javatests_twa/thirdparty/src/org/chromium/twa/thirdparty/TestThirdPartyProvider.java`.
  08. Implement
      `chrome/test/android/javatests_twa/thirdparty/src/org/chromium/twa/thirdparty/TestThirdPartyShareActivity.java`.
  09. Implement
      `chrome/test/android/javatests_twa/thirdparty/AndroidManifest.xml`.
  10. Add both helper APKs to `additional_apks` in
      [`chrome/android/BUILD.gn`](/chrome/android/BUILD.gn).
  11. Mark Milestone 1 complete in the Progress section.
  12. Build targets with `autoninja -C out/Default chrome_public_test_apk`.
  13. Build desktop targets with
      `autoninja -C out/DesktopDefault chrome_public_test_apk`.
  14. Format files with `git cl format`.
  15. Run presubmit checks with `git cl presubmit -u --force`.
- **Interfaces and Dependencies:**
  1. Target `javatests_twa_java` uses `//build/android:build_java` and
     `//third_party/androidx:androidx_browser_browser_java`.
- **Validation and Acceptance:**
  1. Both `JavatestsTwa.apk` and `JavatestsTwaThirdParty.apk` build cleanly.
  2. Format and presubmit checks exit with code 0.

### Milestone 2: Add cross-UID TWA CUJ tests [3/N]

- **Concrete Steps:**
  01. Add `ConcurrentHttpsTestServer.java`
      (`chrome/android/javatests/src/org/chromium/chrome/browser/browserservices/ConcurrentHttpsTestServer.java`)
      and `TwaCujIntegrationTest.java` to sources in
      [`chrome/android/javatests/BUILD.gn`](/chrome/android/javatests/BUILD.gn).
  02. Add `//net/data/ssl/certificates/ok_cert.pem` to data in
      [`chrome/android/javatests/BUILD.gn`](/chrome/android/javatests/BUILD.gn).
  03. Implement `ConcurrentHttpsTestServer.java` with live TLS, host-scoped DAL
      responses, and `ScalableTimeout.scaleTimeout(5000)` socket timeouts.
  04. Implement `TwaCujIntegrationTest.java` test setup with
      `@ImportantFormFactors(DeviceFormFactor.DESKTOP)`,
      `MockCertVerifierRuleAndroid(0 /* net::OK */)`, and teardown.
  05. Implement `testCrossUidVerificationDisplayModesAndDelegationService`.
  06. Implement `testLaunchHandlerModesFocusNavigateExistingAndNavigateNew`.
  07. Implement `testThreeUidFileHandlingReadWriteAndDeniedPermissions`.
  08. Implement `testThreeUidWebShareTargetMultipartPostAndDeniedGrant`.
  09. Mark Milestone 2 complete in the Progress section.
  10. Run tests with
      `tools/autotest.py -C out/Default --run-all chrome/android/javatests/src/org/chromium/chrome/browser/browserservices/TwaCujIntegrationTest.java`.
  11. Run desktop tests with
      `tools/autotest.py -C out/DesktopDefault --run-all chrome/android/javatests/src/org/chromium/chrome/browser/browserservices/TwaCujIntegrationTest.java`.
  12. Format files with `git cl format`.
  13. Run presubmit checks with `git cl presubmit -u --force`.
- **Interfaces and Dependencies:**
  1. `TwaCujIntegrationTest.java` depends on `ConcurrentHttpsTestServer.java`
     and helper APKs.
- **Validation and Acceptance:**
  1. All four core CUJ tests pass on phone and desktop targets.
  2. Format and presubmit checks exit with code 0.

### Milestone 3: Add cross-UID TWA security tests [4/N]

- **Concrete Steps:**
  1. Add
     `testSecurityBoundariesSpoofedExtrasDirectCctFileUriAndInternalProvider` to
     `TwaCujIntegrationTest.java` (with `data:` top-level navigation toolbar
     fallback check for `b:544328873`).
  2. Add `testOpaqueOriginCspSandboxBlocksLaunchQueueAndCrossOriginIsolation` to
     `TwaCujIntegrationTest.java`.
  3. Mark Milestone 3 complete in the Progress section.
  4. Run tests with
     `tools/autotest.py -C out/Default --run-all chrome/android/javatests/src/org/chromium/chrome/browser/browserservices/TwaCujIntegrationTest.java`.
  5. Run desktop tests with
     `tools/autotest.py -C out/DesktopDefault --run-all chrome/android/javatests/src/org/chromium/chrome/browser/browserservices/TwaCujIntegrationTest.java`.
  6. Format files with `git cl format`.
  7. Run presubmit checks with `git cl presubmit -u --force`.
- **Interfaces and Dependencies:**
  1. `TwaCujIntegrationTest.java` reuses the helper APKs and test server from
     earlier milestones.
- **Validation and Acceptance:**
  1. All six tests in `TwaCujIntegrationTest.java` pass cleanly.
  2. Format and presubmit checks exit with code 0.

### Milestone 4: Update test guide for cross-UID TWA E2E [5/N]

- **Concrete Steps:**
  1. Update ONLY Section `2. Client-App Trusted Web Activities (TWAs)` in the
     [Android test guide](/components/webapps/docs/android_testing_guide.md).
  2. Add `@see TwaCujIntegrationTest` annotation to
     [`TrustedWebActivityTestUtil.java`](/chrome/android/javatests/src/org/chromium/chrome/browser/browserservices/TrustedWebActivityTestUtil.java).
  3. Verify compilation with `autoninja -C out/Default chrome_public_test_apk`.
  4. Verify desktop compilation with
     `autoninja -C out/DesktopDefault chrome_public_test_apk`.
  5. Audit harness freshness across `components/webapps/AGENTS.md`,
     `components/webapps/README.md`, and `components/webapps/_agents/`.
  6. Mark Milestone 4 complete in the Progress section.
  7. Audit documentation links and layout.
  8. Format files with `git cl format`.
  9. Run presubmit checks with `git cl presubmit -u --force`.
- **Interfaces and Dependencies:**
  1. Milestone 4 updates documentation and Javadoc comments in
     `TrustedWebActivityTestUtil.java`.
- **Validation and Acceptance:**
  1. The test guide accurately reflects TWA CUJ coverage.
  2. Format and presubmit checks exit with code 0.

## 7. Artifacts and Notes

- Design Doc: [design doc](../designs/2026-11-12-android-twa-cuj-e2e-design.md)
- Android Test Guide:
  [Android test guide](/components/webapps/docs/android_testing_guide.md)
- Bug: `b:578656916`

## 8. Outcomes & Retrospective

1. **Delivered suites:** The team shipped three-UID TWA coverage across
   `TwaCujIntegrationTest` (including [CL 6/N](https://crrev.com/c/8893073)
   Desktop `window.open` tests) and `TwaCujSecurityIntegrationTest` (split
   across CLs 4a through 4d).
2. **Verified platform range:** `ConcurrentHttpsTestServer`, trampoline relaunch
   guards, and Android 13+ data-less `ACTION_VIEW` and `ACTION_SEND` intent
   filters stabilized both suites during verification across Android 13 through
   Android 17 and Desktop Android.
3. **Plan deviations:** Implementation extracted `TwaCujTestRule` from
   `TwaCujIntegrationTest`, split `TwaTestContracts` (constants),
   `TwaSessionClient`, and `TwaLaunchIntentBuilder` out of the helper activities
   and providers in `javatests_twa/`, moved security tests into a separate
   suite, and adapted spoof checks to single-use verified-data tokens.
4. **Tracked follow-ups:** Separate follow-ups track cross-origin `blob:`
   navigation exit, a `CurrentPageVerifier` status audit for CSP-sandboxed
   pages, and Desktop `target="_blank"` `noopener` handling.
