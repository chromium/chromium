# Testing Web Apps on Android

This document describes how to test Android Web Apps (WebAPKs and TWAs) manually
and via automated tests.

## Manual Testing on Emulator

To test manually using an emulator:

### 1. Setup a Test PWA

You can use a public PWA (like `https://pokedex.org`) or serve one locally.

- **Using a public PWA**: No server setup needed! Just use the URL
  `https://pokedex.org`.
- **Serving locally**:
  1. Use Python to serve a directory with a manifest:
     `python3 -m http.server 8000`.
  2. Forward the port to the emulator: `adb reverse tcp:8000 tcp:8000`.

### 2. Disable Verification for Testing

To trust a TWA or WebAPK during local testing with developer builds, you must
bypass Chrome's security checks.

#### For TWAs (Digital Asset Links)

Chrome requires DAL verification to run a TWA in app mode. To bypass this for a
test URL:

- Pass the flag to Chrome:
  `--disable-digital-asset-link-verification-for-url="https://pokedex.org"`
- Example using build wrapper:
  `out/<Dir>/bin/chrome_public_apk launch --args="--disable-digital-asset-link-verification-for-url=https://pokedex.org"`
- Example using adb command line (requires "Enable command line on non-rooted
  devices" in `chrome://flags`):
  `adb shell "echo '_ --disable-digital-asset-link-verification-for-url=https://pokedex.org' > /data/local/tmp/chrome-command-line"`

#### For WebAPKs (Signature Verification)

Chrome verifies that WebAPKs are signed by the trusted WebAPK minting server.
Locally built debug WebAPKs will fail this check. To bypass this:

- Pass the flag to Chrome: `--skip-webapk-verification`
- Example using build wrapper:
  `out/<Dir>/bin/chrome_public_apk launch --args="--skip-webapk-verification"`

### 3. Install a Test TWA (via Bubblewrap)

You can use [Bubblewrap](https://github.com/GoogleChromeLabs/bubblewrap) to
generate an APK for your test site and install it:
`adb install path/to/generated.apk`

### 4. Install a Test WebAPK (via Chrome)

To test WebAPK installation:

1. Open Chrome on the emulator.
2. Navigate to your test PWA URL (e.g., `https://pokedex.org`).
3. Wait for the install prompt or select "Install app" from the Chrome menu.
4. Verify that the app is installed and appears in the app drawer.

### 5. Verify in Chrome Site Settings

1. Open the installed TWA or WebAPK on the emulator.
2. Go to Chrome > Settings > Site Settings > All Sites.
3. Look for your test site and see if it shows that it is managed by an app or
   has delegated permissions.

## Automated Tests

Chromium has several test suites that cover Web App functionality on Android. To
keep this guide maintainable, tests are grouped by directory and feature area.

Run any test file or directory (Java instrumentation, host-side Robolectric
JUnit, or C++ unit tests) with `tools/autotest.py`, which automatically selects
and builds the matching test target:

```bash
tools/autotest.py -C out/<Dir> <path/to/test_file_or_directory>
```

### 1. Instrumentation Tests (Java/JUnit4)

These tests run on an emulator or physical device to test UI, integration, and
lifecycle. Unlike host-side JUnit tests below, instrumentation tests cannot run
without an active device.

#### Emulator Prerequisite

To start the recommended local development emulator (x64 image, emulator window,
and networking enabled):

```bash
tools/android/avd/avd.py start -v \
    --avd-config tools/android/avd/proto/android_google_apis_x64.textpb \
    --emulator-window --no-read-only --enable-network
```

For more options and configuration details, see:

- [Using an Android Emulator](/docs/android_emulator.md)

- [Clank Noogler Guide: Step 5 - Start an emulator](http://go/clank-noogler/get_the_code_and_build_it.md#step-5-start-an-emulator)
  (Google internal)

- [Clank Android Emulator Tips](http://go/clank-emulator) (Google internal)

#### Coverage and Limitations by App Type

1. **WebAPKs**
   ([`chrome/android/javatests/src/org/chromium/chrome/browser/webapps/`](../../../chrome/android/javatests/src/org/chromium/chrome/browser/webapps/)):

   - **What it can test**:
     - **Three-UID E2E dispatch and share flows**: Tests launch
       `JavatestsWebApk.apk` (`org.chromium.webapk.test`) from
       `ChromePublicTestSupport.apk` (`org.chromium.chrome.tests.support`)
       across three Linux UIDs.
     - **Multipart POST share targets**: The third-UID helper stages files and
       grants transient read permissions through `JavatestsWebApk.apk` to
       Chrome.
     - **Cross-UID security boundaries**: Tests verify that Chrome rejects
       ungranted URIs, internal provider paths, file schemes, and spoofed
       extras.
     - **Shortcuts and standalone UI**: Tests verify static shortcut launches,
       out-of-scope toolbar fallback, standalone display mode, and WebAPK
       services.
     - **Install and tab history cleanup**: Tests verify install flows,
       pre-scope history cleanup on tab transfer, and startup manifest updates.
   - **What it cannot test**:
     - **Server APK generation and store installs**: Tests pre-install
       `JavatestsWebApk.apk` and stub server responses. Live app-store installs
       and OS package-installer swaps stay out of scope.
     - **Release-key signature checks**: Helper APKs use local debug keys
       instead of production keys. Unit tests cover production signature checks
       separately.
     - **Dynamic manifest changes**: The build compiles static scopes, runtime
       permissions, share targets, and shortcuts into `JavatestsWebApk.apk`.

2. **Client-App Trusted Web Activities (TWAs)**
   ([`chrome/android/javatests/src/org/chromium/chrome/browser/browserservices/`](../../../chrome/android/javatests/src/org/chromium/chrome/browser/browserservices/)):

   - **What it can test**:
     - **Cross-UID client launch**: `chrome_public_test_apk` pre-installs
       `JavatestsTwa.apk` (`org.chromium.twa.test`) and
       `JavatestsTwaThirdParty.apk` (`org.chromium.twa.thirdparty`) from
       [`chrome/test/android/javatests_twa/`](../../../chrome/test/android/javatests_twa/).
       `TwaCujTestRule`, `TwaCujIntegrationTest`, and
       `TwaCujSecurityIntegrationTest` launch `TestTwaLauncherActivity` in a
       separate UID to bind Chrome `CustomTabsService` and send real cross-UID
       intents.
     - **Live Digital Asset Links and App Links checks**: Tests serve real
       `/.well-known/assetlinks.json` statements that match the test TWA
       certificate. Chrome verifies those statements over HTTPS to enable
       verified TWA mode and service delegation. Suites also verify
       `PackageManager` App Links queries.
     - **Post-launch TWA UI and navigation**: Tests verify standalone,
       minimal-UI, immersive, and window-controls-overlay display modes, plus
       launch handler modes. Desktop tests verify `window.open` and springboard
       reparenting for manifest-excluded paths. Suites also verify out-of-scope
       toolbar fallback, "Running in Chrome" disclosures, orientation, and
       edge-to-edge layout.
     - **Cross-UID file delivery and share targets**: The third-UID helper
       stages files in a private provider and shares them through the TWA client
       to Chrome. Tests verify read grants, write grants, and multipart POST
       uploads. They also verify `launchQueue` suppression on CSP-sandboxed
       opaque origins and out-of-scope redirects.
     - **Bound service delegation IPC**: Chrome binds across UIDs to
       `org.chromium.twa.test` (`TestTwaDelegationService`) for extra-command
       IPC after live DAL checks. Chrome binds to
       `org.chromium.chrome.tests.support` (`TestTrustedWebActivityService`) for
       permissions
       ([`permissiondelegation/`](../../../chrome/android/javatests/src/org/chromium/chrome/browser/browserservices/permissiondelegation/)),
       notifications, contacts, and digital goods
       ([`digitalgoods/`](../../../chrome/android/javatests/src/org/chromium/chrome/browser/browserservices/digitalgoods/)).
     - **Cross-UID security boundaries**: Tests verify unexported
       `CustomTabActivity` and `TranslucentCustomTabActivity` isolation,
       stripped spoofed verified-data tokens, and confused-deputy filtering of
       ungranted URIs. They also verify blocked Chrome internal `FileProvider`
       URIs (including numeric `user@authority` variants) and rejected `file://`
       and schemeless POSIX paths. Navigation checks verify toolbar fallback for
       unverified origins and `data:` URLs. Out-of-scope `target="_blank"` links
       with `rel="opener"` open a browser tab on Desktop and trigger toolbar
       fallback on phones and tablets.
   - **What it cannot test**:
     - **Play Store installs and release keys**: The harness pre-installs helper
       APKs signed with local debug keys. Production Play Store signatures and
       OS installers stay out of scope.
     - **Live network DNS, public CA TLS, and remote Digital Asset Links**:
       Tests run with local host resolver rules, `MockCertVerifierRuleAndroid`,
       and local HTTPS servers. Live DNS lookups, public CA certificate checks,
       and remote asset-link servers stay out of scope.
     - **Host-browser selection**: The test client binds directly to
       `org.chromium.chrome.tests`. Tests bypass production host-browser
       selection (such as `TwaProviderPicker` in `android-browser-helper`).
     - **Third-party OS runtime permission isolation**: `JavatestsTwa.apk`
       declares no runtime permissions. OS runtime permission delegation relies
       on `TestTrustedWebActivityService` stubs in
       `org.chromium.chrome.tests.support`.

3. **Auto-Minted TWAs**
   ([`chrome/android/javatests/src/org/chromium/chrome/browser/webapps/`](../../../chrome/android/javatests/src/org/chromium/chrome/browser/webapps/)):

   - **What it can test**:
     - **Android 17+ real-OS installation and confirmation**: Tests verify real
       OS `WebAppManager` installation and separate-UID APK generation.
       In-process `UiDevice` calls confirm or cancel the OS dialog, and the
       installed app launches into Chrome in standalone mode.
     - **Hermetic installer pipeline and standalone UI**: On all SDK levels, a
       test delegate intercepts the installer bridge. Tests verify coordinator
       handoff and standalone TWA display without the OS module.
   - **What it cannot test**:
     - **Real-OS installation on Android 16 and earlier**: Android 16 and
       earlier releases lack the WebApp Mainline module. Therefore, tests cannot
       generate OS packages on those images.
     - **Hermetic multi-UID boundaries**: In hermetic delegate mode, tests run
       inside the Chrome package and UID. They do not cross OS UID boundaries.
     - **Live Digital Asset Links**: Real-OS tests use a plain-HTTP loopback
       server and an ephemeral OS key. Loopback runs on 127.0.0.1 therefore
       require local DAL overrides instead of live HTTPS checks.

4. **Install Prompts & Bottom Sheets**
   ([`chrome/android/javatests/src/org/chromium/chrome/browser/webapps/`](../../../chrome/android/javatests/src/org/chromium/chrome/browser/webapps/)):

   - **What it can test**:
     - **Installability and prompt routing**: Manifest installability
       evaluation, bottom-sheet rendering, and Universal Install dialog routing
       (install versus shortcut versus opening an existing app).
   - **What it cannot test**:
     - **Post-trigger installation and launch**: Installing or launching an app
       package beyond the dialog trigger boundary.

### 2. Host-Side JUnit Tests (Java)

These Robolectric unit tests run on the development host JVM without requiring
an emulator or device.

- **What they can test**: Fast JVM verification of registration, storage, update
  state machines, install UI mediators, and auto-minted TWA installer logic
  against mocked OS services.
- **What they cannot test**: Native C++ or Blink behavior, real `Activity`
  lifecycles, or multi-process Android UID and Binder enforcement.
- **Directories**:
  - [`chrome/android/junit/src/org/chromium/chrome/browser/webapps/`](../../../chrome/android/junit/src/org/chromium/chrome/browser/webapps/):
    WebAPK and webapp registration, storage, lifecycle, and update logic.
  - [`chrome/android/junit/src/org/chromium/chrome/browser/browserservices/`](../../../chrome/android/junit/src/org/chromium/chrome/browser/browserservices/)
    (including `permissiondelegation/` and `ui/`): Trusted Web Activity
    verification, delegation, and UI controllers.
  - [`components/webapps/browser/android/java/src/org/chromium/components/webapps/`](../browser/android/java/src/org/chromium/components/webapps/):
    Install UI mediators, web app utilities, and auto-minted TWA installer unit
    tests.

### 3. WebAPK Shell & Client Library Tests

These tests cover the standalone WebAPK shell APK and client runtime libraries
in isolation from full Chrome and Blink integration (see
[`chrome/android/webapk/README.md`](../../../chrome/android/webapk/README.md)
for specialized shell APK details).

- **What they can test**: Shell APK launch trampolines, service IPC, splash
  screens, and cryptographic APK signature validation.
- **What they cannot test**: Full Chrome browser tab hosting, Blink manifest
  parsing, or end-to-end browser-to-server update pipelines.
- **Directories**:
  - [`chrome/android/webapk/libs/client/junit/`](../../../chrome/android/webapk/libs/client/junit/)
    (Host-side JUnit)
  - [`chrome/android/webapk/libs/runtime_library/javatests/`](../../../chrome/android/webapk/libs/runtime_library/javatests/)
    (Instrumentation)
  - [`chrome/android/webapk/shell_apk/junit/`](../../../chrome/android/webapk/shell_apk/junit/)
    (Host-side JUnit)
  - [`chrome/android/webapk/shell_apk/javatests/`](../../../chrome/android/webapk/shell_apk/javatests/)
    (Instrumentation)

### 4. C++ Unit Tests (Android-specific)

These tests cover shared native installability and WebAPK data pipelines in
isolation from the Android Java framework, `Activity` lifecycles, and
`PackageManager`.

- **What they can test**: Native installability evaluation, app banner
  promotion, WebAPK proto building, icon hashing, and install prompt settings.
- **What they cannot test**: Android Java UI, `Activity` launches,
  `PackageManager` queries, or OS `WebAppManager` service calls.
- **Directories**:
  - [`components/webapps/browser/android/`](../browser/android/)
  - [`components/webapps/browser/banners/`](../browser/banners/) (Shared, but
    relevant to Android promotion)
  - [`components/webapps/browser/installable/`](../browser/installable/)
    (Shared, but relevant to Android installability)
