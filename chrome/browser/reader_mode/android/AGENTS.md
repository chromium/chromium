# Reader Mode Android UI (`chrome/browser/reader_mode/android`)

For rules shared across platforms (viewer URLs, lifetimes, naming), see
[../AGENTS.md](../AGENTS.md).

## Module boundary

- `//chrome/browser/reader_mode/android:java` is a module that
  `//chrome/android:chrome_java` depends on. Do not add `chrome_java` deps to
  it. The `:junit` target asserts this with `assert_no_deps`. If you need
  something from `chrome_java`, move it or add an interface in a modularized
  target.
- `ReaderModeManager` gets window-scoped objects from
  `FullscreenManagerSupplier` and `BrowserControlsVisibilityManagerSupplier`.
  `BrowserControlsStateProviderSupplier` is read-only. Do not widen it to return
  `BrowserControlsVisibilityManager`. Add a sibling supplier key instead, so
  read-only callers do not get write access.

## Java tests

- A static `*ForTesting` setter must save the old value and restore it with
  `ResettersForTesting.register()`, as
  `ReaderModeActionRateLimiter#setInstanceForTesting()` does. The test runner
  resets generated `*Jni.setInstanceForTesting()` overrides.
- `ReaderModeManager` keeps muted sites in a static set that production code
  also writes. Tests that create a `ReaderModeManager` must call
  `clearSavedSitesForTesting()` in `setUp()`, as `ReaderModeManagerTest` does.
