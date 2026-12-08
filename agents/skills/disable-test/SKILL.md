---
name: disable-test
description: >-
  Guide for disabling Chromium tests (C++, Android Java, or WebUI).
  Use this skill when you need to disable a failing or flaky test case.
---

# Disabling Chromium Tests

This guide provides instructions on how to disable test cases in Chromium,
covering C++ tests, WebUI tests, Android Java tests, and `.filter` files.

## C++ and WebUI Tests

### Step 1: Verify Failures at HEAD and Confirm Disabling Scope

Before disabling a test (including adding entries to `.filter` files), use the
`luci` skill (`third_party/depot_tools/agents/skills/luci/SKILL.md`) to confirm
that it is actively failing or flaking at `HEAD` on the target branch and to
determine the scope:

1. **Check CI test history (`-subrealm=ci`):**
   ```sh
   luci analysis test-history -project=chromium -subrealm=ci \
     -test-substring='<Class#method_or_MethodName>' [-variant="builder:<BUILDER>"]
   ```
   (Use `-testid='<FULL_RESULTDB_TEST_ID>'` in single quotes when you already
   have the canonical ID, or `-project=chrome` for internal Chrome builds.
   ResultDB structured IDs use `#` between fixture/class and method for both C++
   GTests and Java JUnit tests, e.g. `MyTestFixture#MyTestCase`.) Confirm the
   test has recent failures/flakes on `ci` at `HEAD` on the target builder — not
   an issue already fixed, failing only on a different branch or builder
   configuration, or tryjob noise from CLs under test. Note a recent failing
   `build-<BUILD_ID>` and the canonical `<FULL_RESULTDB_TEST_ID>` from the
   output.
2. **Inspect the failure verdict and logs for batch/fixture state bleed:**
   ```sh
   luci verdict get -invocationid=build-<BUILD_ID> -testid='<FULL_RESULTDB_TEST_ID>'
   # For a specific run attempt's stack trace and tags:
   luci test-result get -invocationid=build-<BUILD_ID> \
     -testid='<FULL_RESULTDB_TEST_ID>' -resultid=<RESULT_ID>
   ```
   (Non-passing `verdict get` and `test-result get` inline top failure artifacts
   automatically; use `luci artifact list` / `head` / `tail` if you need
   additional artifacts.) Confirm the failure mode matches the bug and is not
   caused by an earlier test in the same `@Batch` class or fixture — either an
   explicit `CascadingFailureException` or silent state bleed from a prior
   passing test (e.g., an unclosed dialog, snackbar, tab, or singleton override;
   see the `android-test-batching` skill). Disabling a victim of state bleed
   merely shifts the failure onto the next test in the batch.
3. **Determine the disabling scope** from the affected builders:
   - **All Platforms:** The test fails everywhere.
   - **Platform Specific:** The test fails only on specific platforms (e.g.,
     Linux, Windows, Mac, ChromeOS, Android).
   - **Configuration Specific:** The test fails only in specific configurations
     (e.g., ASAN, MSAN, Debug builds).

**If the user hasn't specified the scope, ask for confirmation before
proceeding.**

### Step 2: Obtain Bug Reference

**If the user hasn't provided a Buganizer ID (e.g., crbug.com/123456), ask them
for one before proceeding.** Every disabled test MUST be tracked by a bug to
ensure it eventually gets fixed and re-enabled.

### Step 3: Disable Tests

#### C++ Tests (GTest)

For regular C++ tests (including unit tests and browser tests), use the
`DISABLED_` prefix.

##### All Platforms

Prefix the test name directly with `DISABLED_`.

```c++
// TODO(crbug.com/123456): Flaky on all platforms.
TEST_F(MyTestFixture, DISABLED_MyTestCase) {
  ...
}
```

##### Platform or Configuration Specific

Use `#if` with `BUILDFLAGs` to define a `MAYBE_` macro.

```c++
#include "build/build_config.h"
#include "build/chromeos_buildflags.h"

// TODO(crbug.com/123456): Flaky on Linux and ChromeOS.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#define MAYBE_MyTestCase DISABLED_MyTestCase
#else
#define MAYBE_MyTestCase MyTestCase
#endif
TEST_F(MyTestFixture, MAYBE_MyTestCase) {
  ...
}
```

Common BUILDFLAGs:

- `IS_LINUX`, `IS_WIN`, `IS_MAC`, `IS_CHROMEOS`, `IS_ANDROID`,
  `IS_DESKTOP_ANDROID`, `IS_IOS`
- `ADDRESS_SANITIZER` (for ASAN), `MEMORY_SANITIZER` (for MSAN)

#### WebUI Tests (Mocha)

Follow the "Disabling tests" section in `docs/webui/testing_webui.md`
(https://chromium.googlesource.com/chromium/src/+/main/docs/webui/testing_webui.md#disabling-tests).
Prefer disabling individual Mocha test cases with `test.skip()` (or
`suite.skip()`) rather than disabling the C++ GTest suite, and for
platform-specific skips use `<if expr>` to choose between `test.skip()` and
`test()` on a shared function so the test stays type-checked on all platforms.

### Step 4: Documentation Requirement

**ALWAYS** include a `TODO` comment with a link to the Buganizer issue obtained
in Step 2, and include `Test history:` and `Failed build:` lines in the CL
description for each disabled test:

```text
Test history: https://ci.chromium.org/ui/test/chromium/<URL_ENCODED_TEST_ID>
Failed build: https://ci.chromium.org/ui/b/<BUILD_ID>
```

### Step 5: Validation

1. **Build** the relevant test target (e.g., `unit_tests`, `browser_tests`,
   `interactive_ui_tests`).
2. **Run the entire test fixture or `@Batch` class** (not just the single
   disabled test) to confirm the disabled test is skipped (`SKIPPED` or
   `DISABLED`) AND that skipping it does not cause sibling tests in the same
   fixture or batch to fail:
   ```sh
   ./out/Default/browser_tests --gtest_filter=MyTestFixture.*
   ```
3. **Run Presubmits** to ensure everything is passing.
   ```sh
   git cl presubmit -u --force
   ```

## Android Java Tests

Follow Steps 1, 2, 4, and 5 above to verify failures at `HEAD`, obtain a bug ID,
include `Test history:` and `Failed build:` in the CL description, and validate
the full test class. Android Java tests use JUnit annotations rather than name
prefixes or preprocessor macros, and the supported annotations depend on whether
the test is a host-side Robolectric test or an on-device instrumentation test.
Every temporary disablement MUST link to a bug (via
`message = "https://crbug.com/<BUG_ID>"` where supported, or a comment
`// https://crbug.com/<BUG_ID>` for annotations like `@DisableIf.Device` that
have no `message` parameter).

### Robolectric Host Tests (`chrome_junit_tests`, etc.)

Only `@DisabledTest` works in Robolectric tests (`@DisableIf` annotations are
**not** evaluated by the Robolectric test runner):

```java
import org.chromium.base.test.util.DisabledTest;

@Test
@DisabledTest(message = "https://crbug.com/123456")
public void testMyTestCase() {
  ...
}
```

### Instrumentation Tests (`chrome_public_test_apk`, etc.)

#### All Configurations

Annotate the method (or class) with `@DisabledTest`:

```java
import org.chromium.base.test.util.DisabledTest;

@Test
@DisabledTest(message = "https://crbug.com/123456")
public void testMyTestCase() {
  ...
}
```

#### Conditional Temporary Disablement (`@DisableIf`)

Use `@DisableIf` when a test is temporarily failing or flaky on specific Android
SDK levels or device form factors so coverage remains active elsewhere:

```java
import android.os.Build.VERSION_CODES;
import org.chromium.base.test.util.DisableIf;
import org.chromium.ui.base.DeviceFormFactor;

// Specific Android SDK level:
@DisableIf.Build(
    sdk_is_greater_than = VERSION_CODES.VANILLA_ICE_CREAM,
    message = "https://crbug.com/123456")

// Specific device form factor (PHONE, TABLET, DESKTOP) — no `message` param, use a comment:
@DisableIf.Device(DeviceFormFactor.DESKTOP) // https://crbug.com/123456
```

#### Permanent Applicability Restrictions (`@Restriction`)

If a test is **inherently not applicable** to a form factor or device type by
design (rather than temporarily broken), use `@Restriction` instead of
`@DisableIf`:

```java
import org.chromium.base.test.util.Restriction;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.DeviceRestriction;

// Only valid on phones:
@Restriction(DeviceFormFactor.PHONE)

// Not applicable on automotive devices:
@Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
```
