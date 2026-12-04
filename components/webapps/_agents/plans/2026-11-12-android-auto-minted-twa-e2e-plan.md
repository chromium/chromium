---
id: 2026-11-12-android-auto-minted-twa-e2e
title: 'Plan: Android 17 Auto-Minted TWA End-to-End Tests'
project: components/webapps
author: dmurph@chromium.org
status: in-progress
date: '2026-11-12'
design_doc: ../designs/2026-11-12-android-auto-minted-twa-e2e-design.md
bug: b:581835118, b:577227466
---

<!--
**Agent Preamble:**

> Read `/components/webapps/AGENTS.md` before executing milestones.
> Run `git cl format` and `git cl presubmit -u --force` before completing
> each milestone. Pause for user confirmation between milestones on
> standalone plans, or proceed autonomously when running under
> `harness-project`.
> Keep `id` and `date` set to the creation date. When `status` becomes
> `"completed"`, add `completion_date: "YYYY-MM-DD"` to the frontmatter.
-->

# Execution Plan: Android 17 Auto-Minted TWA End-to-End Tests

## 1. Purpose / Big Picture

This plan establishes full end-to-end (E2E) test coverage on Android 17
(`CINNAMON_BUN`) for Auto-Minted Trusted Web Activities (TWAs). Developers and
CI bots will verify real OS APK generation through `WebAppManager.install()`,
`InstallConfirmActivity` confirmation and cancellation, separate-UID
attribution, and cross-process launch into `org.chromium.chrome.tests`. This
plan also fixes three pre-existing lifetime and ordering bugs in
[`AddToHomescreenCoordinator`](/components/webapps/browser/android/add_to_homescreen_coordinator.cc)
and prepares E2E verification for manifest capabilities.

## 2. Context and Orientation

1. **Installer Bridge:**
   [`twa_installer.h`](/components/webapps/browser/android/twa_installer.h),
   [`twa_installer.cc`](/components/webapps/browser/android/twa_installer.cc),
   and
   [`TwaInstaller.java`](/components/webapps/browser/android/java/src/org/chromium/components/webapps/TwaInstaller.java)
   forward TWA installs from Chrome to Android's `WebAppManager`.
2. **Host-Side Unit Tests:**
   [`TwaInstallerTest.java`](/components/webapps/browser/android/java/src/org/chromium/components/webapps/TwaInstallerTest.java)
   tests `TwaInstaller` request properties and observer callbacks on
   Robolectric.
3. **Integration Test Suite:**
   [`TwaInstallerIntegrationTest.java`](/chrome/android/javatests/src/org/chromium/chrome/browser/webapps/TwaInstallerIntegrationTest.java)
   runs hermetic delegate tests on all SDKs and real-OS E2E tests on Android 17+
   images.
4. **Install Coordinator:**
   [`add_to_homescreen_coordinator.h`](/components/webapps/browser/android/add_to_homescreen_coordinator.h)
   and
   [`add_to_homescreen_coordinator.cc`](/components/webapps/browser/android/add_to_homescreen_coordinator.cc)
   dispatch `TwaInstaller::Install` and bind `RecordEventForAppMenu`.
5. **Coordinator E2E Tests:**
   [`AddToHomescreenInstallTest.java`](/chrome/android/javatests/src/org/chromium/chrome/browser/webapps/AddToHomescreenInstallTest.java)
   and
   [`AddToHomescreenAddShortcutTest.java`](/chrome/android/javatests/src/org/chromium/chrome/browser/webapps/AddToHomescreenAddShortcutTest.java)
   verify app-menu, app-banner, and shortcut flows end-to-end.
6. **DAL Verification:**
   [`OriginVerifier.java`](/components/content_relationship_verification/android/java/src/org/chromium/components/content_relationship_verification/OriginVerifier.java)
   and
   [`ChromeOriginVerifier.java`](/chrome/browser/android/browserservices/verification/java/src/org/chromium/chrome/browser/browserservices/verification/ChromeOriginVerifier.java)
   control Digital Asset Links checks and command-line overrides.
7. **Testing Docs:** The
   [Android testing guide](/components/webapps/docs/android_testing_guide.md)
   documents test coverage for Android WebAPKs and TWAs.

## 3. Progress

- [x] **Prerequisite: Fix `AddToHomescreenCoordinator` TWA crashes**
- [x] **Milestone \[1/N\]: Add auto-minted TWA E2E design and plan docs**
- [x] **Milestone \[2/N\]: Add Android 17 auto-minted TWA E2E tests**
- [ ] **Milestone \[3/N\]: Add minted TWA launch and shortcut E2E tests**
- [ ] **Milestone \[4/N\]: Add minted TWA file and share E2E tests**

## 4. Surprises & Discoveries

1. **Single `UiAutomation` Connection:** `ChromeJUnit4ClassRunner` holds the
   process-wide `UiAutomation` connection, so external
   `adb shell uiautomator dump` returns an empty hierarchy. Instead,
   `UiDevice.getInstance(InstrumentationRegistry.getInstrumentation())` reuses
   that connection in-process and reads Compose semantics cleanly.
2. **Android 17 Package and Button Variants:** SDK 37 emulator build
   `CE2A.260420.050` runs `InstallConfirmActivity` under
   `com.google.android.webapp.service` with positive button `"Allow"`. Newer
   AOSP `main` builds use `com.google.android.webapp` with `"Install"`.
   `clickInstallConfirmButton` matches
   `^com\.(google\.)?android\.webapp(\.service)?\z` and case-insensitive
   `Install|Allow`, then traverses `.getParent()` to the clickable
   `android.view.View` inside a `StaleObjectException` loop. `SAFE_PACKAGE_NAME`
   accepts both `com.android.webapp` and `com.google.android.webapp` prefixes.
   It excludes minter and service packages before `pm uninstall` runs.
3. **Deterministic Test-Browser Selection:** `WebAppApkGenerator` stamps
   `android.support.customtabs.trusted.LAUNCHING_BROWSER` with `callingPackage`
   (`org.chromium.chrome.tests`). The minted APK launch intent therefore routes
   directly into Chrome-under-test instead of pre-installed
   `com.android.chrome`.
4. **`OriginVerifier` Local Host Check:** In Milestone `[2/N]`, tests use
   `127.0.0.1` and `DISABLE_DIGITAL_ASSET_LINK_VERIFICATION` because
   `MockCertVerifierRuleAndroid` only mocks TLS inside Chrome. The external OS
   `WebApp` service runs outside Chrome's process. In Milestone `[3/N]`,
   plain-HTTP `localhost` passes `OriginVerifier.validate()`'s plain-HTTP host
   check without `DISABLE_DIGITAL_ASSET_LINK_VERIFICATION` once the rolled
   WebApp module supports `localhost` intent-filters. Tests can verify
   synchronous records via `spoofVerification` or serve certificate fingerprints
   from `PackageUtils.getCertificateSHA256FingerprintForPackage(mintedPkg)` at
   `/.well-known/assetlinks.json`.
5. **Coordinator Lifetime Bugs in `AddToHomescreenCoordinator`:**
   `OnDataAvailable` bound raw `content::WebContents*` into
   `RecordEventForAppMenu` and passed `java_coordinator_` directly into
   `Java_AddToHomescreenCoordinator_onFlowCompleted`, which destroys `this`. A
   `content::WeakDocumentPtr` checked with `rfh->IsActive()` and a local
   `ScopedJavaLocalRef<jobject>` fix both bugs. `ShowForAppBanner` also enforces
   `CHECK(weak_manager)` and `CHECK(weak_manager->web_contents())`. Six batched
   tests in `AddToHomescreenInstallTest` verify these lifecycle guards with zero
   C++ test seams.
6. **Prior Shortcut Crash in `AddToHomescreenCoordinator`:**
   `OnUserTitleAvailable` returned early for `AppType::TWA` before it checked
   `AppBannerSettingsHelper::APP_MENU_OPTION_ADD_TO_HOMESCREEN`.
   `OnDataAvailable` then rewrote `app_type = AppType::SHORTCUT` and triggered a
   crash on `CHECK(mediator_)`. Checking for shortcuts before TWAs eliminates
   this defect, and `testAddShortcutWithAutoMintedTwaEnabledDoesNotCrash`
   verifies the fix.

## 5. Decision Log

1. **2026-11-12 (Dual-Mode Coverage):** The harness keeps
   `InstallDelegateForTesting` active on `SDK <= 36` bots and gates real-OS
   tests behind `@MinAndroidSdkLevel(CINNAMON_BUN)` and
   `isWebAppMinterInstalled`. Rationale: This choice preserves CQ coverage while
   Android 17+ bots run real-OS E2E verification.
2. **2026-11-12 (In-Process `UiDevice`):** The harness drives
   `InstallConfirmActivity` with semantic `UiDevice` queries and `.getParent()`
   traversal instead of OS bypass flags. Rationale: Mobile Bundled App
   compliance on Android forbids consent bypasses, and external `uiautomator`
   dumps fail.
3. **2026-11-12 (Localhost Plain-HTTP DAL Support):** The test configures plain
   HTTP on `localhost` with DAL verification active in Milestone `[3/N]`.
   Rationale: The OS WebApp service accepts plain HTTP on local host names.
4. **2026-11-12 (Independent Prerequisite Bugfix CL):** The plan isolates
   coordinator fixes on branch `a2hs-coordinator-twa-fixes` off `origin/main`.
   Java tests verify the fixes with zero C++ seams. Rationale: This keeps crash
   fixes decoupled from test features and supersedes stale CL
   `crrev.com/c/8531226`.
5. **2026-11-12 (Literal `[k/N]` Stacked Layout):** The documentation and test
   stack uses literal `[1/N]`, `[2/N]`, `[3/N]`, and `[4/N]` branches.
   Rationale: Stack indicators stay maintainable as downstream capability CLs
   land.
6. **2026-11-12 (Cross-UID Content Provider):** Content-URI requests from
   `ChromePublicTestSupport.apk` (`org.chromium.chrome.tests.support`, GN target
   `chrome_public_test_support_apk`) provide a genuine three-UID grant hop.
   Sibling Chain 2A ([CL 8810894](https://crrev.com/c/8810894)) adds
   `TestCrossUidLaunchActivity` and `TestCrossUidContentProvider` and remains
   unlanded off `origin/main`. `TestCrossUidLaunchActivity` accepts an arbitrary
   `targetIntent` extra to target dynamically minted `com.android.webapp<hash>`
   packages. Rationale: If `org.chromium.chrome.tests` owns the
   `ContentProvider`, Chrome already holds intrinsic read access to its own URI.
   This self-ownership masks bugs where the intermediate minted TWA APK drops
   `FLAG_GRANT_READ_URI_PERMISSION` or `ClipData` when it forwards intents.

## 6. Plan of Work (Milestones)

### Branch Structure and Dependencies

- **Prerequisite CL (Unstacked, off `origin/main`):** Branch
  `a2hs-coordinator-twa-fixes` ([CL 8810696](https://crrev.com/c/8810696)):
  `[webapps] Fix AddToHomescreenCoordinator TWA crashes`. Fixes
  `WeakDocumentPtr` active checks, shortcut order, `ScopedJavaLocalRef<jobject>`
  lifetime, and `ShowForAppBanner` preconditions. Tests in
  `AddToHomescreenInstallTest.java` and `AddToHomescreenAddShortcutTest.java`
  verify the fixes with zero C++ seams.
- **Milestone [1/N] (Root Docs CL, off `origin/main`):** Branch
  `twa-installer-real-os-e2e-docs` ([CL 8805027](https://crrev.com/c/8805027)):
  `[webapps] Add auto-minted TWA E2E design and plan [1/N]`.
- **Milestone [2/N] (Test Suite, stacked on [1/N]):** Branch
  `twa-installer-real-os-e2e` ([CL 8799234](https://crrev.com/c/8799234)):
  `[webapps] Add Android 17 auto-minted TWA E2E tests [2/N]`. Includes real-OS
  confirm and cancel tests, `"null"` setting teardown, and minter cleanup. Also
  updates the **Auto-Minted TWAs** entry under **Coverage and Limitations by App
  Type** in the
  [Android testing guide](/components/webapps/docs/android_testing_guide.md).
- **Milestone [3/N] (AVD-Roll Gated, stacked on [2/N]):** Branch
  `twa-installer-real-os-capabilities-e2e`:
  `[webapps] Add minted TWA launch and shortcut E2E tests [3/N]`.
- **Milestone [4/N] (AVD-Roll + Helper APK Gated, stacked on [3/N]):** Branch
  `twa-installer-real-os-cross-uid-e2e`:
  `[webapps] Add minted TWA file and share E2E tests [4/N]`. Depends on sibling
  Chain 2A ([CL 8810894](https://crrev.com/c/8810894)).

### Prerequisite Bugfix: Fix `AddToHomescreenCoordinator` TWA crashes

- **Branch Base:** `origin/main` (branch `a2hs-coordinator-twa-fixes`).
- **Review CL:** [CL 8810696](https://crrev.com/c/8810696) (supersedes
  `crrev.com/c/8531226`).
- **Concrete Steps:**
  01. Read `/components/webapps/browser/android/add_to_homescreen_coordinator.h`
      and
      `/components/webapps/browser/android/add_to_homescreen_coordinator.cc`.
  02. Check `CHECK(data_fetcher_->web_contents())` and
      `CHECK(data_fetcher_->web_contents()->GetPrimaryMainFrame())` in
      `OnUserTitleAvailable` and `OnDataAvailable`.
  03. In `OnUserTitleAvailable`, if `app_menu_type_ ==`
      `AppBannerSettingsHelper::APP_MENU_OPTION_ADD_TO_HOMESCREEN`, set
      `app_type = AppType::SHORTCUT` before the `app_type == AppType::TWA` early
      return.
  04. Change `RecordEventForAppMenu` to accept `content::WeakDocumentPtr` from
      `web_contents->GetPrimaryMainFrame()->GetWeakDocumentPtr()`.
  05. In `RecordEventForAppMenu`, check
      `content::RenderFrameHost* rfh = document_ptr.AsRenderFrameHostIfValid()`.
      If `rfh` is null or `!rfh->IsActive()`, return early.
  06. In `OnUserTitleAvailable` and `OnDataAvailable`, pass
      `data_fetcher_->web_contents()->GetPrimaryMainFrame()`
      `->GetWeakDocumentPtr()` into `RecordEventForAppMenu`.
  07. In `OnDataAvailable`, copy `java_coordinator_` into a local
      `base::android::ScopedJavaLocalRef<jobject>` before calling
      `Java_AddToHomescreenCoordinator_onFlowCompleted`.
  08. In `ShowForAppBanner`, enforce `CHECK(weak_manager)` and
      `CHECK(weak_manager->web_contents())`.
  09. Add six batched tests in
      [`AddToHomescreenInstallTest.java`](/chrome/android/javatests/src/org/chromium/chrome/browser/webapps/AddToHomescreenInstallTest.java)
      with zero C++ test seams. Cover app-menu install, tab closure, navigation,
      and app-banner accept, cancel, and failure.
  10. Add `testAddShortcutWithAutoMintedTwaEnabledDoesNotCrash` to
      [`AddToHomescreenAddShortcutTest.java`](/chrome/android/javatests/src/org/chromium/chrome/browser/webapps/AddToHomescreenAddShortcutTest.java).
  11. Format modified files with `git cl format`.
  12. Run `git cl presubmit -u --force`.
  13. Run
      `tools/autotest.py -C out/<Dir> chrome/android/javatests/src/org/chromium/chrome/browser/webapps/AddToHomescreenInstallTest.java`.
  14. Run
      `tools/autotest.py -C out/<Dir> chrome/android/javatests/src/org/chromium/chrome/browser/webapps/AddToHomescreenAddShortcutTest.java`.
- **Validation and Acceptance:**
  - All six batched tests in `AddToHomescreenInstallTest` pass.
  - Zero crashes occur when the tab closes mid-install.
  - Zero `appinstalled` events or `Webapp.Install.DisplayMode2` records occur
    after cross-document navigation.
  - `testAddShortcutWithAutoMintedTwaEnabledDoesNotCrash` opens the shortcut
    dialog without hitting `CHECK(mediator_)`.

### Milestone \[1/N\]: Add auto-minted TWA E2E design and plan docs

- **Branch Base:** `origin/main` (branch `twa-installer-real-os-e2e-docs`).
- **Review CL:** [CL 8805027](https://crrev.com/c/8805027).
- **Concrete Steps:**
  1. Author the design doc in
     `components/webapps/_agents/designs/2026-11-12-android-auto-minted-twa-e2e-design.md`.
  2. Author the plan doc in
     `components/webapps/_agents/plans/2026-11-12-android-auto-minted-twa-e2e-plan.md`.
  3. Verify that the bug fields reference both `b:581835118` and `b:577227466`.
  4. Ensure literal plain HTTP strings avoid plain URL protocol prefixes.
  5. Format modified files with `git cl format`.
  6. Run `git cl presubmit -u --force`.
  7. Audit both documents for Simplified Technical English (ASD-STE100)
     compliance.
- **Validation and Acceptance:**
  - Gerrit checks pass with zero Tricium link and comment warnings.

### Milestone \[2/N\]: Add Android 17 auto-minted TWA E2E tests

- **Branch Base:** Stacks on Milestone [1/N] (branch
  `twa-installer-real-os-e2e`).
- **Review CL:** [CL 8799234](https://crrev.com/c/8799234).
- **Concrete Steps:**
  01. Add `setInstallResultObserverForTesting` on the `WebAppManager.install()`
      path in
      `/components/webapps/browser/android/java/src/org/chromium/components/webapps/TwaInstaller.java`.
  02. Assert observer success and cancellation callbacks inside
      `testStart_InstallSuccess` and `testStart_InstallCancelledByUser` in
      `/components/webapps/browser/android/java/src/org/chromium/components/webapps/TwaInstallerTest.java`.
  03. Add `testRealOsInstallConfirmAndLaunchAutoMintedTwa` and
      `testRealOsCancelInstallConfirmDialog` to
      `/chrome/android/javatests/src/org/chromium/chrome/browser/webapps/TwaInstallerIntegrationTest.java`.
  04. If the saved `enable_webapp_minter` value is `"null"` or empty, run
      `settings delete global enable_webapp_minter`.
  05. Otherwise, restore the saved `enable_webapp_minter` value.
  06. Clear cached verifications with
      `ChromeOriginVerifier.clearCachedVerificationsForTesting()`.
  07. Stop all four minter package variants in the teardown routine.
  08. Match minters with regex `^com\.(google\.)?android\.webapp(\.service)?\z`.
  09. Check `current.isEnabled()` before a button click.
  10. Update the **Auto-Minted TWAs** entry under **Coverage and Limitations by
      App Type** in the
      [Android testing guide](/components/webapps/docs/android_testing_guide.md).
  11. Format modified files with `git cl format`.
  12. Run `git cl presubmit -u --force`.
  13. Run
      `tools/autotest.py -C out/<Dir> components/webapps/browser/android/java/src/org/chromium/components/webapps/TwaInstallerTest.java`.
  14. On an Android 17+ device or emulator, run
      `tools/autotest.py -C out/<Dir> chrome/android/javatests/src/org/chromium/chrome/browser/webapps/TwaInstallerIntegrationTest.java`.
  15. Validate desktop builds (`is_desktop_android = true`) with
      `tools/autotest.py -C out/<DesktopDir> chrome/android/javatests/src/org/chromium/chrome/browser/webapps/TwaInstallerIntegrationTest.java`.
- **Validation and Acceptance:**
  - Real-OS confirmation and cancellation tests pass 3/3 on phone
    (`ci/android-17-x64-rel`) and desktop
    (`ci/android-desktop-x64-rel-17-tests`) builders.
  - Global system settings reset deterministically after execution.

### Milestone \[3/N\]: Add minted TWA launch and shortcut E2E tests

- **Branch Base:** Stacks on Milestone [2/N] (branch
  `twa-installer-real-os-capabilities-e2e`).
- **Prerequisite:** Android 17 AVD image rolls with updated WebApp module.
- **Concrete Steps:**
  1. Confirm that the AVD image contains the updated WebApp Mainline module.
  2. Add test manifests under `/chrome/test/data/banners/` for `manifest_id`,
     `display_override`, `launch_handler`, and `shortcuts`.
  3. Add real-OS tests in `TwaInstallerIntegrationTest.java` for `manifest_id`,
     `display_override`, `launch_handler`, and `shortcuts`.
  4. Add a real-OS test on `localhost` to verify plain-HTTP `OriginVerifier`
     support.
  5. Format modified files with `git cl format`.
  6. Run `git cl presubmit -u --force`.
  7. Run phone tests with
     `tools/autotest.py -C out/<Dir> chrome/android/javatests/src/org/chromium/chrome/browser/webapps/TwaInstallerIntegrationTest.java`.
  8. Run desktop tests (`is_desktop_android = true`) with
     `tools/autotest.py -C out/<DesktopDir> chrome/android/javatests/src/org/chromium/chrome/browser/webapps/TwaInstallerIntegrationTest.java`.
- **Validation and Acceptance:**
  - Manifest capability tests pass on phone (`ci/android-17-x64-rel`) and
    desktop (`ci/android-desktop-x64-rel-17-tests`) builders.

### Milestone \[4/N\]: Add minted TWA file and share E2E tests

- **Branch Base:** Stacks on Milestone [3/N] (branch
  `twa-installer-real-os-cross-uid-e2e`).
- **Prerequisite:** Milestone [3/N] complete, `ChromePublicTestSupport.apk`
  ready, and sibling Chain 2A ([CL 8810894](https://crrev.com/c/8810894)) landed
  on `origin/main`.
- **Concrete Steps:**
  1. Add test manifests under `/chrome/test/data/banners/` for `file_handlers`
     and `share_target`.
  2. Add real-OS tests in `TwaInstallerIntegrationTest.java` for cross-UID
     `file_handlers` and `share_target` with `ChromePublicTestSupport.apk`.
  3. Use `TestCrossUidLaunchActivity` and `TestCrossUidContentProvider` from
     sibling Chain 2A ([CL 8810894](https://crrev.com/c/8810894)) to target
     dynamically minted `com.android.webapp<hash>` packages.
  4. If file paths or test rules changed, update
     `/components/webapps/AGENTS.md`.
  5. Update the
     [Android testing guide](/components/webapps/docs/android_testing_guide.md)
     with test patterns for manifest capabilities.
  6. Format all edited files with `git cl format`.
  7. Run `git cl presubmit -u --force`.
  8. Run phone tests with
     `tools/autotest.py -C out/<Dir> chrome/android/javatests/src/org/chromium/chrome/browser/webapps/TwaInstallerIntegrationTest.java`.
  9. Run desktop tests (`is_desktop_android = true`) with
     `tools/autotest.py -C out/<DesktopDir> chrome/android/javatests/src/org/chromium/chrome/browser/webapps/TwaInstallerIntegrationTest.java`.
- **Validation and Acceptance:**
  - Cross-UID `file_handlers` and `share_target` tests pass on phone
    (`ci/android-17-x64-rel`) and desktop
    (`ci/android-desktop-x64-rel-17-tests`) builders.

## 7. Artifacts and Notes

1. **Parent Design Document:**
   [`2026-11-12-android-auto-minted-twa-e2e-design.md`](../designs/2026-11-12-android-auto-minted-twa-e2e-design.md)
2. **Review CLs:**
   - Prerequisite CL: [CL 8810696](https://crrev.com/c/8810696)
   - Root Docs CL \[1/N\]: [CL 8805027](https://crrev.com/c/8805027)
   - Real-OS E2E CL \[2/N\]: [CL 8799234](https://crrev.com/c/8799234)
3. **Tracking Bugs:** `b:581835118`, `b:577227466`
4. **Testing Reference:** The **Auto-Minted TWAs** entry under **Coverage and
   Limitations by App Type** in the
   [Android testing guide](/components/webapps/docs/android_testing_guide.md).

## 8. Outcomes & Retrospective

_(To be filled upon completion of the final milestone)_
