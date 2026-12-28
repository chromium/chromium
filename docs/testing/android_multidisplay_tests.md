# Multi-display instrumentation tests on desktop Android

This page explains how to write instrumentation tests that add extra,
simulated displays to Android 17 desktop devices, with `SimulatedDisplayRule`
and `SimulatedDisplayTestUtils` from
[`org.chromium.ui.test.util.multidisplay`](/ui/android/javatests/src/org/chromium/ui/test/util/multidisplay/).

[TOC]

## What the framework does

The framework creates displays with the OS overlay-display mechanism (the
`overlay_display_devices` global setting), so the displays are real to Android
and to Chrome: they have their own ids, sizes, densities and places in the
display topology, and windows can be launched on them and moved between them.

The split of responsibility is:

* **The framework tracks OS state.** A display with the requested size and
  density exists, is usable, and is gone afterwards, and its removal leaves no
  desk behind. The app under test holds the browser role.
* **Tests are responsible for tracking Chrome state.** Whether Chrome reacted
  correctly, for example whether it recreated its activity or relaid its UI, is
  for the test to assert.

## Writing a test

```java
@RunWith(ChromeJUnit4ClassRunner.class)
@DoNotBatch(reason = "Moves tasks between displays")
@Restriction(DeviceFormFactor.DESKTOP_FREEFORM)
@MinAndroidSdkLevel(Build.VERSION_CODES.CINNAMON_BUN)
public class ExampleTest {
    @Rule(order = 0)
    public SimulatedDisplayRule mDisplays = new SimulatedDisplayRule();

    @Rule(order = 1)
    public FreshCtaTransitTestRule mCtaRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Test
    @LargeTest
    public void openWindowOnExternalDisplay() {
        mCtaRule.startOnBlankPage();
        SimulatedDisplay external = mDisplays.addDisplay(DisplaySpec.FHD_LANDSCAPE_160);

        Activity window =
                SimulatedDisplayTestUtils.launchOnDisplay(
                        BrowserWindowType.NORMAL, mCtaRule.getActivity(), external.getDisplayId());

        assertEquals(external.getDisplayId(), window.getDisplay().getDisplayId());
    }
}
```

### Required annotations

Every test class that uses the rule must have both
`@Restriction(DeviceFormFactor.DESKTOP_FREEFORM)` and
`@MinAndroidSdkLevel(Build.VERSION_CODES.CINNAMON_BUN)`. Without them, the rule
fails the test on unsupported devices instead of skipping it.

### Rule order

Declare the display rule with `order = 0`, outside the activity or transit
rule. Specifying this will allow the rule to set up before Chrome and tear down
after Chrome.

### Displays

`addDisplay(DisplaySpec)` returns a `SimulatedDisplay`, the test's handle to
that display. Keep it: helpers take its `getDisplayId()`, and `remove` takes
the handle. The OS chooses display ids, so don't go looking for displays in
`DisplayManager`.

| `DisplaySpec` | Geometry | Use |
|---|---|---|
| `FHD_LANDSCAPE_160` | 1920×1080 px at 160 dpi | A standard 1080p external monitor |
| `sameAsPrimary()` | The primary display's size and density, read at run time | A move that keeps the activity (same density) |
| `differentDensityFromPrimary()` | 1920×1080 px at 160 dpi, or 240 dpi if the primary display is at 160 dpi | A move that recreates the activity (different density) |
| `PHONE_SIZED` | 1080×2400 px at 420 dpi (about 411×914 dp) | A display below the 600 dp tablet threshold |
| `QHD_PORTRAIT_149` | 1440×2560 px at 149 dpi | Portrait, non-standard density |
| `new DisplaySpec(w, h, dpi)` | Custom, 100–4096 px and 120–640 dpi | Anything else |

At most four simulated displays can exist at once, the OS limit. A fifth
`addDisplay` throws. `remove` leaves the other displays and their ids alone.
A window on the removed display moves to the default display, as it does when a
monitor is unplugged. `getDisplays()` returns the displays that currently
exist, in the order added.

### Rule scope and batching

* **`@Rule`**: setup and teardown run around each test method. Displays are
  gone after every method.
* **`@ClassRule`** on a static field: setup runs once before the first method
  (and `@BeforeClass`), teardown once after the last (and `@AfterClass`).
  Displays stay until a test removes them or the class ends. Use it only with
  `@Batch(Batch.PER_CLASS)`: an unbatched method runs in its own process, so a
  class rule would set up and tear down per method anyway. A cleanup failure in
  class scope is reported as an exception in `@AfterClass`, which fails every
  test in a batched class.

The same rule instance cannot be applied in both scopes at once.

## Helpers

`SimulatedDisplayTestUtils` contains helpers for a set of common operations.

### Open a Chrome window: `launchOnDisplay`

`launchOnDisplay(int windowType, Activity sourceActivity, int displayId)` opens
a new **freeform** window of the given type on the display and returns its
activity. In Chrome the window type is a `BrowserWindowType`:

| Type | Created by | Notes |
|---|---|---|
| `NORMAL` | `MultiInstanceOrchestrator.createNewWindow` | Launch display and bounds passed as `ActivityOptions` |
| `POPUP` | `PopupCreator.createNewPopup` | Needs `@EnableFeatures(UiAndroidFeatures.ANDROID_USE_DISPLAY_TOPOLOGY)` |

Any other type throws. A `POPUP` launch throws up front when Chrome's display
topology is unavailable. `AndroidUseDisplayTopology` is on by default in tests,
so this only matters for tests that disable it.

The helper waits until the new activity is resumed on the target display in
multi-window mode. If the window lands elsewhere or is not freeform, it fails.
It never moves or resizes a window to correct it.

The window is opened through an injected `WindowLauncher`, called on the test
thread. Chrome's implementation, `ChromeMultiDisplayTestUtils`, is registered
with `@ServiceImpl` in `chrome/test/android`; in an APK without an
implementation, `launchOnDisplay` throws. Before it opens a window, Chrome's
launcher waits until Chrome itself has learned about the target display.

### Focus a window: `focusWindow`

A window opened with `launchOnDisplay` gets the focus, but on some OS builds
WindowManager doesn't tell WM Shell that the focused display changed
(b/518655428). `focusWindow(Activity)` works around that: it touches the center
of the window, without clicking, and waits until WM Shell considers the window
focused. Nothing may cover the center of the window.

Call it before `remove` if the test expects the window to come to the front of
the default display: WM Shell leaves a window that it doesn't consider focused
behind the ones that are there.

### Move a Chrome window: `moveToDisplay`

`moveToDisplay(Activity, int displayId)` and the overload that takes `Rect`
bounds move the activity's task with `ActivityManager.AppTask.moveTaskTo`. A
platform error, or a result on another display, fails the test. The helper
returns the activity in the same task that is resumed on the target display:
the same instance after a same-density move, or a new one if Chrome recreated
it after a move to a different density. It waits as `waitForTaskOnDisplay`
does. Keep using the returned activity.

### Start a move without waiting: `startMoveToDisplay`

`startMoveToDisplay(Activity, int displayId)` and its `Rect` overload request
the same move as `moveToDisplay` and return straight away. Use them when
something else waits for the result, such as the Trigger of a Public Transit
Trip, whose Conditions start their timeouts before the Trigger runs. A platform
exception from the request fails the test at once. An error, or a result on
another display, that the platform reports later is only logged, so the caller's
wait is what fails the test.

### Wait for a task: `waitForTaskOnDisplay`

`waitForTaskOnDisplay(int taskId, int displayId)` is for a task that something
else moves. For example, after `remove` takes a display out from under a window,
the OS moves the window's task to the default display, and to the front there if
the window had the focus:

```java
int taskId = window.getTaskId();
SimulatedDisplayTestUtils.focusWindow(window);
mDisplays.remove(display);
Activity survivor =
        SimulatedDisplayTestUtils.waitForTaskOnDisplay(taskId, Display.DEFAULT_DISPLAY);
```

It waits until an activity in the task is resumed on the display and returns
it: the same instance, or a new one if Chrome recreated it. Waiting on the task
rather than on any activity matters when another window was on the target
display all along. It causes nothing to happen.

### Wait for a Chrome window: `waitForActivityOnDisplay`

`waitForActivityOnDisplay(Class<T>, int displayId)` is for windows the test did
not place itself, such as a popup opened by a page. It waits until a resumed
activity of the class reports the display and returns it. It causes nothing to
happen.

## Implementation notes

### Readiness

`addDisplay` returns once the display is valid and in the OS display topology,
and, on desktop images, once the launcher's home screen has started on it. Each
helper waits for the result it needs with `CriteriaHelper`; nothing sleeps for
a fixed time. The device must be awake and unlocked when the tests start: the
OS keeps a new display off while the device is asleep.

The rule also works around these WM Shell problems:

* While SystemUI restarts, WM Shell's commands print nothing. The rule retries
  them, in setup and teardown, until WM Shell is up again.
* If the default display has desks but none is active, activities start
  fullscreen there and can't be moved to another display. Setup activates a
  desk, and the rule leaves it active when its scope ends.
* A race can destroy a new display's desk but leave its id behind, and moving a
  window to that display then crashes SystemUI (b/524658065, b/583620455).
  `addDisplay` checks for this, and replaces the display with a new one that has
  another id.

### Desks left by a removed display

When a display that still has a window is removed, the OS moves its desk to the
default display and never deletes it (b/591866546). When its scope ends, the
rule removes every desk on the default display that was not there at the start,
closing any windows still in them. `remove` does not do this, so with
`@ClassRule` such desks stay until the class ends.

## What the framework does not cover

* Web windowing APIs (`window.getScreenDetails()`, `requestFullscreen` with a
  target screen) and the window-management permission.
* A fullscreen option for `launchOnDisplay`, and window types other than
  `NORMAL` and `POPUP`.
* Asserting window bounds, global-coordinate helpers, and cursor movement
  across displays.
* Public Transit Stations or Conditions for displays.
* Robolectric fakes or native browser tests.
* Android below 17 (API 37) and non-desktop devices.
