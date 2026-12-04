---
id: 2026-11-12-android-webapk-cuj-e2e
title: 'Plan: Cross-UID WebAPK CUJ & Security E2E'
project: components/webapps
author: dmurph@chromium.org
status: completed
date: '2026-11-12'
completion_date: '2026-11-13'
design_doc: ../designs/2026-11-12-android-webapk-cuj-e2e-design.md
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

## 1. Purpose / Big Picture

This plan implements authentic three-UID CUJ and security tests for Android
WebAPKs in `chrome_public_test_apk`. Developers gain real cross-process
instrumentation coverage across Android phones and Android Desktop
(`out/<DesktopDir>`, with `is_desktop_android = true`). The test architecture
eliminates JNI mocks and validates real Binder grant boundaries.

## 2. Context and Orientation

Prior WebAPK instrumentation tests ran from Chrome's own UID
(`org.chromium.chrome.tests`). Synthetic activity launches hid
`checkUriPermission` checks and confused-deputy bugs. This project delivers an
unmocked three-UID test architecture across a 3-CL `[1/N]` stack:

1. `[1/N]` `webapk-cuj-1-docs`: Commits the design and execution plan documents.
2. `[2/N]` `webapk-cuj-2-plumbing`: Adds
   `chrome/test/android/test_cross_uid/src/org/chromium/chrome/tests/support/TestCrossUidContentProvider.java`,
   `chrome/test/android/test_cross_uid/src/org/chromium/chrome/tests/support/TestCrossUidLaunchActivity.java`,
   [`javatest_manifest_config_delta.json`](/chrome/android/webapk/shell_apk/manifest/javatest_manifest_config_delta.json),
   and the namespace fallback for the shortcut XML parser in
   [`WebApkIntentDataProviderFactory.java`](/chrome/android/java/src/org/chromium/chrome/browser/webapps/WebApkIntentDataProviderFactory.java).
3. `[3/N]` `webapk-cuj-e2e`: Delivers end-to-end integration tests in
   [`WebApkIntegrationTest.java`](/chrome/android/javatests/src/org/chromium/chrome/browser/webapps/WebApkIntegrationTest.java),
   updates
   [`android_testing_guide.md`](/components/webapps/docs/android_testing_guide.md),
   and verifies harness freshness.

Topology components:

1. **UID A (`org.chromium.chrome.tests`):** Chrome browser runtime under test.
2. **UID B (`org.chromium.webapk.test`):** `JavatestsWebApk.apk` shell package.
3. **UID C (`org.chromium.chrome.tests.support`):**
   `ChromePublicTestSupport.apk` hosting `TestCrossUidContentProvider` and
   `TestCrossUidLaunchActivity`.

Related tracks:

1. Client-App TWAs live on the sibling Chain 2B stack rather than on
   `origin/main`. That stack holds `2026-11-12-android-twa-cuj-e2e-design.md`
   and `2026-11-12-android-twa-cuj-e2e-plan.md`.

## 3. Progress

- [x] **Milestone 1 ([2/N]): Cross-UID WebAPK test plumbing, helper APK, and
  shortcut parser fallback**
- [x] **Milestone 2 ([3/N]): Cross-UID WebAPK CUJ tests, security boundary
  validation, testing guide update, and harness freshness audit**

## 4. Surprises & Discoveries

1. **AAPT2 Namespace Removal:** `compile_resources.py` passes
   `--no-xml-namespaces` to `aapt2`. As a result, XML attribute lookups with
   explicit Android namespace URIs fail. Attribute resolution requires null
   namespace fallback retries in `WebApkIntentDataProviderFactory`.
2. **BAL Blocks on Android 14 to 17:** Background Activity Launch (BAL) rules on
   Android block intent launches from helper `ContentProvider` calls.
3. **Freeform Trampoline Relaunch on Android Desktop:** Window placement updates
   on Android Desktop trigger `relaunchActivityLocked`. All 15
   `android:configChanges` flags plus a `KEY_LAUNCHED` guard in
   `savedInstanceState` prevent duplicate intent dispatch.
4. **Automatic ClipData Migration:** When an intent lacks `ClipData`, Android
   migrates `EXTRA_STREAM` into new `ClipData` instances. Negative tests attach
   empty plain-text `ClipData` items to suppress URI permissions.
5. **Idle Service Worker Timeout:** `PendingShareTargetPost` waits up to 5
   seconds per share test without a Service Worker.
   `@Features.EnableFeatures("ShareTargetWaitForServiceWorker:timeout/50ms")` on
   the three share tests eliminates 15 seconds of test runtime across three POST
   share test methods.

## 5. Decision Log

1. **2026-11-12:** Structure the WebAPK CUJ deliverables into an exact 3-CL
   `[1/N]` stack so each change remains reviewable and independently testable.
2. **2026-11-12:** Template `res/xml/shortcuts.xml` in
   `chrome/android/webapk/shell_apk/BUILD.gn` via `mustache_pass` and override
   it via `resource_overlay = true` over `_static_resources`. Keep
   `res/xml/shortcuts.xml` in `_static_resources` because `prepare_resources.py`
   requires all `res/` files in `sources`. This avoids a move to `res_template/`
   and avoids a `current_shell_apk_version` bump in `PRESUBMIT.py`. Pass
   `manifest_package` from `invoker.apk_package_name` in `extra_variables`.
3. **2026-11-12:** Host UID C test providers for WebAPKs in
   `ChromePublicTestSupport.apk`. This isolates WebAPK work from
   `JavatestsTwaThirdParty.apk` on the sibling Chain 2B stack. That TWA helper
   APK does not live on `origin/main` yet.
4. **2026-11-12:** Defer consolidation of UID C providers with
   `JavatestsTwaThirdParty.apk` until both Chain 2A and Chain 2B land on
   `origin/main`.

## 6. Plan of Work (Milestones)

### Milestone 1 ([2/N]): Cross-UID WebAPK test plumbing, helper APK, and shortcut parser fallback

- **Concrete Steps:**
  01. Update `chrome/android/webapk/shell_apk/BUILD.gn` to template
      `res/xml/shortcuts.xml` via `mustache_pass` with `delta_config_file` and
      `extra_variables`. Keep `res/xml/shortcuts.xml` in `_static_resources`
      because `prepare_resources.py` requires all `res/` files in `sources`.
      Override it via `resource_overlay = true` in `_resources` to avoid a move
      to `res_template/` and a `current_shell_apk_version` bump.
  02. Pass `manifest_package` from `invoker.apk_package_name` in
      `extra_variables`.
  03. Update
      `chrome/android/java/src/org/chromium/chrome/browser/webapps/WebApkIntentDataProviderFactory.java`
      to retry null XML namespaces.
  04. Enable multipart file-upload metadata and `shortcut_1` in
      `chrome/android/webapk/shell_apk/manifest/javatest_manifest_config_delta.json`.
  05. Implement
      `chrome/test/android/test_cross_uid/src/org/chromium/chrome/tests/support/TestCrossUidContentProvider.java`
      with cache-directory files (`getCacheDir()/shared`), read-only `openFile`
      enforcement, and grant revocation.
  06. Implement
      `chrome/test/android/test_cross_uid/src/org/chromium/chrome/tests/support/TestCrossUidLaunchActivity.java`
      with a translucent theme, 15 config changes, and `KEY_LAUNCHED` guards.
  07. Register components in
      `chrome/test/android/chrome_public_test_support/AndroidManifest.xml`. Add
      `chrome/test/android/test_cross_uid/BUILD.gn` and reference it from
      `chrome/test/android/chrome_public_test_support/BUILD.gn`.
  08. Compile targets with
      `autoninja -C out/Default chrome_public_test_apk chrome_public_test_support_apk javatests_webapk`.
  09. Compile desktop targets with
      `autoninja -C out/<DesktopDir> chrome_public_test_apk chrome_public_test_support_apk javatests_webapk`.
  10. Run observable unit test:
      `tools/autotest.py -C out/Default chrome/browser/android/browserservices/intents/java/src/org/chromium/chrome/browser/browserservices/intents/WebApkInfoTest.java`.
  11. Format files with `git cl format`.
  12. Run presubmit checks with `git cl presubmit -u --force`.
  13. Mark Milestone 1 `[x]` in the Progress section.
- **Interfaces and Dependencies:**
  1. Modifies `WebApkIntentDataProviderFactory` parser logic.
  2. Adds test provider authorities `org.chromium.chrome.tests.support.provider`
     and `org.chromium.chrome.tests.support.provider.control`.
  3. Adds test activity
     `org.chromium.chrome.tests.support.TestCrossUidLaunchActivity`.
- **Validation and Acceptance:**
  1. Test support targets build cleanly across phone and desktop targets.
  2. Presubmit checks pass with zero warnings.

### Milestone 2 ([3/N]): Cross-UID WebAPK CUJ tests, security boundary validation, testing guide update, and harness freshness audit

- **Concrete Steps:**
  01. Update
      `chrome/android/javatests/src/org/chromium/chrome/browser/webapps/WebApkIntegrationTest.java`
      with the 50 ms timeout flag for `ShareTargetWaitForServiceWorker`.
  02. Add `testCrossUidMultipartShareTextAndFile` for combined text and file
      upload over real three-UID boundaries. This method replaces legacy
      `@DisabledTest` `testShare` (`crbug.com/40709668`).
  03. Add `testShareRejectsUnauthorizedAndSpoofedUris` for denial of ungranted
      URIs, POSIX paths, and internal FileProvider paths.
  04. Add `testDirectWebappLauncherStripsSpoofedVerifiedShareData` to confirm
      Chrome strips spoofed verified share extras.
  05. Add `testShortcutLaunchAndOutOfScopeToolbarFallback` for shortcut dispatch
      and toolbar displays on navigation out of scope.
  06. Add `testInstallReparentingPrunesPreScopeHistory` for tab history cleanup
      on WebAPK tab transfer.
  07. Update the section `Coverage and Limitations by App Type` under
      `Instrumentation Tests (Java/JUnit4)` in
      `components/webapps/docs/android_testing_guide.md`.
  08. Run phone tests:
      `tools/autotest.py -C out/Default --run-all chrome/android/javatests/src/org/chromium/chrome/browser/webapps/WebApkIntegrationTest.java`.
  09. Run desktop tests:
      `tools/autotest.py -C out/<DesktopDir> --run-all chrome/android/javatests/src/org/chromium/chrome/browser/webapps/WebApkIntegrationTest.java`.
  10. Audit `components/webapps/AGENTS.md` and `components/webapps/_agents/`
      files for freshness and accuracy.
  11. Format files with `git cl format`.
  12. Run presubmit checks with `git cl presubmit -u --force`.
  13. Mark Milestone 2 `[x]` in the Progress section.
- **Interfaces and Dependencies:**
  1. Exercises `WebappLauncherActivity`, `SameTaskWebApkActivity`,
     `WebAppLaunchHandler`, `TwaSharingController`, and
     `WebApkReparentingHandler`.
- **Validation and Acceptance:**
  1. All nine tests pass on `ci/android-17-x64-rel`.
  2. Eight active tests pass on `ci/android-desktop-x64-rel-17-tests`.
  3. Harness and documentation links resolve accurately.
  4. Presubmit checks pass with zero warnings.

## 7. Artifacts and Notes

1. Design Document: `../designs/2026-11-12-android-webapk-cuj-e2e-design.md`
2. Primary Bug: `b:578656916`
3. Related Bugs: `b:577227466`, `crbug.com/40709668`

## 8. Outcomes & Retrospective

Milestone 1 and Milestone 2 deliver three-UID WebAPK CUJ and security tests in
`chrome_public_test_apk`. All tests pass on Android phone and desktop targets.
`WebApkIntegrationTest` still calls
`WebApkValidator.setDisableValidationForTesting(true)` because test APKs use
local debug keys.
