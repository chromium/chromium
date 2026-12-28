// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.test.util.multidisplay;

import android.accessibilityservice.AccessibilityServiceInfo;
import android.app.UiAutomation;
import android.hardware.display.DisplayManager;
import android.hardware.display.DisplayTopology;
import android.os.Build;
import android.os.ParcelFileDescriptor;
import android.text.TextUtils;
import android.util.SparseArray;
import android.view.Display;
import android.view.accessibility.AccessibilityWindowInfo;

import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.rules.TestRule;
import org.junit.runner.Description;
import org.junit.runners.model.Statement;

import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.CriteriaNotSatisfiedException;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.test.util.UiRestriction;
import org.chromium.ui.test.util.multidisplay.WmShellWrapper.DeskHealth;
import org.chromium.ui.test.util.multidisplay.WmShellWrapper.DeskRootsDump;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.UncheckedIOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeSet;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;
import java.util.function.Function;

/**
 * A JUnit rule that creates real simulated displays on desktop Android, using the OS overlay
 * display mechanism.
 *
 * <p>The rule guarantees the following:
 *
 * <ul>
 *   <li>A display added with {@link #addDisplay} has the requested size and density and is usable.
 *   <li>Every display is gone once it is removed or the rule's scope ends.
 *   <li>The app under test holds the browser role while the scope is active.
 * </ul>
 *
 * <p>Whether the app reacted correctly is for the test to assert.
 *
 * <p>Tests that use it must carry {@code @Restriction(DeviceFormFactor.DESKTOP_FREEFORM)} and
 * {@code @MinAndroidSdkLevel(Build.VERSION_CODES.CINNAMON_BUN)}. The rule never skips: on any other
 * device it throws an error asking for those annotations.
 *
 * <p>When its scope starts, the rule records the desks on the default display, removes leftover
 * overlay displays, turns display mirroring off and includes the default display in the display
 * topology, and grants the browser role to the app under test if it doesn't hold it. When the scope
 * ends, it removes its displays, removes any desk that was not on the default display at the start,
 * and puts the role and settings back as it found them.
 *
 * <p>If the default display has desks but none is active, activities start fullscreen there and
 * can't be moved to another display. The rule then activates one of the desks when its scope
 * starts, and leaves it active when the scope ends.
 *
 * <p>Declared with {@code @Rule}, the scope is one test method. Declared with {@code @ClassRule},
 * the scope is the whole class: displays stay until a test removes them or the class ends, and the
 * class should be {@code @Batch(Batch.PER_CLASS)}, since an unbatched method runs in its own
 * process anyway.
 */
@NullMarked
public class SimulatedDisplayRule implements TestRule {
    /**
     * The most overlay displays that can exist at once. This is a hard limit in the OS
     * (OverlayDisplayAdapter), not a choice made here: the OS ignores every entry in the overlay
     * setting after the fourth.
     */
    public static final int MAX_DISPLAYS = 4;

    /** Prefix of the name the OS gives every overlay display. */
    static final String OVERLAY_DISPLAY_NAME_PREFIX = "Overlay #";

    static final String OVERLAY_SETTING = "overlay_display_devices";
    static final String MIRROR_SETTING = "mirror_built_in_display";
    static final String TOPOLOGY_SETTING = "include_default_display_in_topology";
    static final String BROWSER_ROLE = "android.app.role.BROWSER";

    static final String UNSUPPORTED_DEVICE_MESSAGE =
            "SimulatedDisplayRule needs an Android 17 (API 37) or later desktop device with"
                    + " freeform windows. Annotate the test class with"
                    + " @Restriction(DeviceFormFactor.DESKTOP_FREEFORM) and"
                    + " @MinAndroidSdkLevel(Build.VERSION_CODES.CINNAMON_BUN) so that it is"
                    + " skipped on other devices.";

    private static final String TAG = "SimDisplayRule";

    /** Value of the setting while the rule is active. Mirroring off. */
    private static final String MIRROR_VALUE = "0";

    /** Value of the setting while the rule is active. Default display in the topology. */
    private static final String TOPOLOGY_VALUE = "1";

    /** RoleManager.MANAGE_HOLDERS_FLAG_DONT_KILL_APP, so the test process survives. */
    private static final String DONT_KILL_APP_FLAG = "1";

    /** Separator between displays in the overlay setting. */
    private static final String DISPLAY_SEPARATOR = ";";

    /** Unscaled timeout of every wait. One move in the spike took 11.5 s. */
    private static final long WAIT_TIMEOUT_MS = 15000;

    static final long CHECK_INTERVAL_MS = 50;

    /** Unscaled time to wait for the OS to show a home screen on a new display. */
    private static final long HOME_SCREEN_TIMEOUT_MS = 5000;

    /** Unscaled time for WM Shell to set up a desk on a new display. */
    private static final long DESK_READY_TIMEOUT_MS = 5000;

    /** How often addDisplay() creates the display before it gives up on getting a usable desk. */
    private static final int MAX_ADD_DISPLAY_ATTEMPTS = 3;

    /** Makes unique ids distinct within a process. */
    private static final AtomicInteger sNextUniqueIdIndex = new AtomicInteger();

    /** The desks on the default display when the scope started, and the displays removed since. */
    private static final class DeskState {
        /** Desk ids at setup. Any other desk found there at teardown is removed. */
        final Set<Integer> mIdsAtSetup;

        /** The active desk at setup, or NO_ACTIVE_DESK. */
        final int mActiveAtSetup;

        /** Displays removed in this scope. WM Shell may still be moving their desks. */
        final Set<Integer> mRemovedDisplayIds = new LinkedHashSet<>();

        DeskState(Set<Integer> idsAtSetup, int activeAtSetup) {
            mIdsAtSetup = idsAtSetup;
            mActiveAtSetup = activeAtSetup;
        }
    }

    /** The displays that currently exist, in the order added. Touched on the test thread only. */
    private final List<SimulatedDisplay> mDisplays = new ArrayList<>();

    /** Secure settings the rule changed, mapped to the recorded value. Null means unset. */
    private final Map<String, @Nullable String> mRecordedSettings = new LinkedHashMap<>();

    /** Whether the rule's scope is running. */
    private boolean mActive;

    /** Whether setup touched device state, so teardown has work to do. */
    private boolean mSetUpStarted;

    private @Nullable DisplayMonitor mMonitor;
    private int mUserId;
    private String mUniqueIdPrefix = "";
    private String mAppPackage = "";

    /**
     * Who held the browser role before the rule granted it to the app. Null if the rule did not
     * grant it, so there is nothing to restore. Empty if nobody held it.
     */
    private @Nullable String mPreviousHolder;

    /** Its shell is replaced in the rule's own tests. */
    private final WmShellWrapper mWmShell;

    /** Null outside a scope. Touched on the test thread only. */
    private @Nullable DeskState mDeskState;

    /** Creates a rule that checks the device it runs on. */
    public SimulatedDisplayRule() {
        this(SimulatedDisplayRule::runShellCommand);
    }

    private SimulatedDisplayRule(Function<String, String> deskShell) {
        mWmShell = new WmShellWrapper(deskShell);
    }

    /**
     * As the public constructor, with the shell that runs desk commands ({@code wm shell
     * desktopmode}) and {@link WmShellWrapper#DUMP_COMMAND} replaced. Other commands are not
     * affected. For the framework's own tests only.
     */
    public static SimulatedDisplayRule createForTesting(Function<String, String> deskShell) {
        return new SimulatedDisplayRule(deskShell);
    }

    @Override
    public Statement apply(Statement base, Description description) {
        boolean isClassScope = description.getMethodName() == null;
        return new Statement() {
            @Override
            public void evaluate() throws Throwable {
                evaluateInScope(base, isClassScope);
            }
        };
    }

    /**
     * Creates a display and returns once it is announced, valid, and in the display topology, and
     * WM Shell has a usable desk on it.
     *
     * <p>A race in WM Shell can destroy a new display's desk and leave its id behind (b/524658065).
     * Moving a window to that display then crashes SystemUI. When that happens, this removes the
     * display and creates another one, with another id.
     *
     * @throws IllegalStateException if {@link #MAX_DISPLAYS} displays exist already.
     */
    public SimulatedDisplay addDisplay(DisplaySpec spec) {
        checkUsable();
        if (mDisplays.size() >= MAX_DISPLAYS) {
            throw new IllegalStateException(
                    "At most " + MAX_DISPLAYS + " simulated displays can exist at once");
        }
        for (int attempt = 1; attempt <= MAX_ADD_DISPLAY_ATTEMPTS; attempt++) {
            String uniqueId = mUniqueIdPrefix + sNextUniqueIdIndex.getAndIncrement();
            int displayId = createOverlayDisplay(spec, uniqueId);
            if (!shouldRecreateDisplay(displayId)) {
                SimulatedDisplay display = new SimulatedDisplay(displayId, spec, uniqueId);
                mDisplays.add(display);
                Log.i(TAG, "Added %s", display);
                return display;
            }
            Log.w(
                    TAG,
                    "Removing display %d, which has no usable desk (attempt %d of %d)",
                    displayId,
                    attempt,
                    MAX_ADD_DISPLAY_ATTEMPTS);
            // Safe although the desk is broken: the display has no windows but the home screen.
            List<Integer> discarded = Collections.singletonList(displayId);
            getDeskState().mRemovedDisplayIds.add(displayId);
            writeOverlaySetting(getOverlayEntries());
            waitForDisplaysGone(discarded);
            waitForNoDesksOn(discarded);
        }
        throw new AssertionError(
                "WM Shell set up no usable desk on "
                        + MAX_ADD_DISPLAY_ATTEMPTS
                        + " new displays in a row for "
                        + spec
                        + ". Moving a window to such a display crashes SystemUI (b/524658065,"
                        + " b/583620455). See the warnings in the log.");
    }

    /**
     * Adds an overlay display to the ones in {@link #mDisplays}, waits until it is announced,
     * valid, in the topology and showing a home screen, and returns its id.
     */
    private int createOverlayDisplay(DisplaySpec spec, String uniqueId) {
        DisplayManager displayManager = getDisplayManager();
        DisplayMonitor monitor = getMonitor();

        // The monitor is already listening, so any display announced from now on is recorded.
        Set<Integer> existing = new HashSet<>(monitor.getAnnounced());
        for (Display display : displayManager.getDisplays()) {
            existing.add(display.getDisplayId());
        }
        List<String> entries = getOverlayEntries();
        entries.add(spec.toOverlaySetting(uniqueId));
        writeOverlaySetting(entries);

        int[] newId = {Display.INVALID_DISPLAY};
        waitFor(
                () -> {
                    for (int id : monitor.getAnnounced()) {
                        if (existing.contains(id)) continue;
                        Display display = displayManager.getDisplay(id);
                        if (display != null && isOverlayDisplay(display)) {
                            newId[0] = id;
                            return;
                        }
                    }
                    throw new CriteriaNotSatisfiedException(
                            "No new overlay display was announced for " + spec);
                });
        int displayId = newId[0];
        waitFor(
                () -> {
                    Display display = displayManager.getDisplay(displayId);
                    if (display == null || !isValid(display)) {
                        throw new CriteriaNotSatisfiedException(
                                "Display " + displayId + " is not valid: " + display);
                    }
                });
        waitFor(
                () -> {
                    if (!isInTopology(displayId)) {
                        throw new CriteriaNotSatisfiedException(
                                "Display "
                                        + displayId
                                        + " is not in the topology: "
                                        + describeTopology());
                    }
                });

        waitForHomeScreen(displayId);
        return displayId;
    }

    /**
     * Waits until WM Shell has set up a desk on a new display, and returns whether the display must
     * be replaced because it has no usable one.
     */
    private boolean shouldRecreateDisplay(int displayId) {
        // The state at the last poll.
        AtomicInteger lastHealth = new AtomicInteger(DeskHealth.SHELL_DOWN);
        AtomicReference<String> lastDetails = new AtomicReference<>("");
        try {
            CriteriaHelper.pollInstrumentationThread(
                    () -> {
                        lastHealth.set(DeskHealth.SHELL_DOWN);
                        // WM Shell records a desk's root before it lists the desk. Reading in the
                        // opposite order keeps a desk added in between from looking like a ghost.
                        Set<Integer> deskIds = mWmShell.readDeskIdsOrThrow(displayId);
                        DeskRootsDump dump = mWmShell.readDeskRoots();
                        @DeskHealth
                        int health = WmShellWrapper.checkDesks(displayId, deskIds, dump);
                        if (health == DeskHealth.UNREADABLE) {
                            // The dump is also unreadable if WM Shell has just gone down.
                            mWmShell.readActiveDeskIdOrThrow(displayId);
                        }
                        lastHealth.set(health);
                        lastDetails.set("Desks: " + deskIds + ". Dump: " + dump);
                        if (health != DeskHealth.READY && health != DeskHealth.GHOST) {
                            throw new CriteriaNotSatisfiedException(
                                    "Desks are not ready on display " + displayId);
                        }
                    },
                    DESK_READY_TIMEOUT_MS,
                    CHECK_INTERVAL_MS);
        } catch (CriteriaHelper.TimeoutException e) {
            // Handled below, by the state at the last poll.
        }

        switch (lastHealth.get()) {
            case DeskHealth.SHELL_DOWN:
                Log.w(
                        TAG,
                        "WM Shell is not up after adding display %d. SystemUI may have crashed.",
                        displayId);
                return true;
            case DeskHealth.READY:
                return false;
            case DeskHealth.GHOST:
                Log.w(
                        TAG,
                        "Display %d has a desk without a root task (b/524658065, b/583620455). %s",
                        displayId,
                        lastDetails.get());
                return true;
            case DeskHealth.WARMING:
                Log.w(
                        TAG,
                        "WM Shell did not finish setting up a desk on display %d; continuing. %s",
                        displayId,
                        lastDetails.get());
                return false;
            default:
                Log.w(
                        TAG,
                        "Can't check the desks on display %d; continuing. The format of `%s` may"
                                + " have changed.",
                        displayId,
                        WmShellWrapper.DUMP_COMMAND);
                return false;
        }
    }

    /**
     * Removes one display and waits until {@link DisplayManager} no longer has it, by id or in
     * {@link DisplayManager#getDisplays()}, and it has left the display topology. The other
     * displays keep their ids.
     *
     * @throws IllegalArgumentException if the display is not one this rule created and still has.
     */
    public void remove(SimulatedDisplay display) {
        checkUsable();
        if (!mDisplays.contains(display)) {
            throw new IllegalArgumentException(
                    display + " was not added by this rule, or was removed already");
        }
        int displayId = display.getDisplayId();
        getDeskState().mRemovedDisplayIds.add(displayId);
        mDisplays.remove(display);
        writeOverlaySetting(getOverlayEntries());
        waitForDisplaysGone(Collections.singletonList(displayId));
        Log.i(TAG, "Removed %s", display);
    }

    /** Returns the displays that currently exist, in the order added. */
    public List<SimulatedDisplay> getDisplays() {
        checkUsable();
        return Collections.unmodifiableList(new ArrayList<>(mDisplays));
    }

    private void evaluateInScope(Statement base, boolean isClassScope) throws Throwable {
        if (mActive) {
            throw new IllegalStateException(
                    "This SimulatedDisplayRule is already active. The same instance cannot be"
                            + " applied in two scopes at once.");
        }
        mActive = true;
        Log.i(TAG, "Starting, scope=%s", isClassScope ? "class" : "method");
        Throwable failure = null;
        try {
            if (!isDeviceSupported()) {
                throw new AssertionError(UNSUPPORTED_DEVICE_MESSAGE);
            }
            setUp();
            base.evaluate();
        } catch (Throwable t) {
            failure = t;
        }
        Throwable cleanupFailure = tearDown();
        mActive = false;
        Log.i(TAG, "Finished, scope=%s", isClassScope ? "class" : "method");
        if (failure != null) {
            if (cleanupFailure != null) failure.addSuppressed(cleanupFailure);
            throw failure;
        }
        if (cleanupFailure != null) throw cleanupFailure;
    }

    private void checkUsable() {
        if (!mActive || !mSetUpStarted) {
            throw new IllegalStateException(
                    "SimulatedDisplayRule can only be used while it is active");
        }
    }

    private void setUp() {
        // Before anything is touched, so that a device that cannot report desks is left as found.
        Set<Integer> deskIds = mWmShell.waitForDefaultDisplayDesks();
        // Read after the desks have settled, since no desk is active until they have.
        int activeDeskId = mWmShell.waitForActiveDeskId(Display.DEFAULT_DISPLAY);
        mDeskState = new DeskState(deskIds, activeDeskId);
        Log.i(TAG, "Desks on the default display at setup: %s (active: %d)", deskIds, activeDeskId);
        if (deskIds.isEmpty()) {
            Log.w(
                    TAG,
                    "WM Shell lists no desks on the default display. Any desk created there during"
                            + " this scope will be removed when it ends.");
        }
        mSetUpStarted = true;
        mMonitor = new DisplayMonitor(getDisplayManager());
        mMonitor.start();
        mUserId = readCurrentUser();
        mAppPackage =
                InstrumentationRegistry.getInstrumentation().getTargetContext().getPackageName();
        mUniqueIdPrefix = "mdtest_" + Long.toString(System.currentTimeMillis(), 36) + "_";

        removeLeftoverOverlays();
        recordAndSetSecureSetting(MIRROR_SETTING, MIRROR_VALUE);
        recordAndSetSecureSetting(TOPOLOGY_SETTING, TOPOLOGY_VALUE);
        grantBrowserRoleIfNeeded();
        ensureDefaultDisplayDeskActive();
    }

    /**
     * Undoes setup in reverse order: displays, desks, role, settings. Returns the failure, if any.
     */
    private @Nullable Throwable tearDown() {
        if (!mSetUpStarted) return null;
        Throwable failure = null;
        failure = runCleanupStep(failure, this::removeAllDisplays);
        failure = runCleanupStep(failure, this::restoreDesks);
        failure = runCleanupStep(failure, this::restoreBrowserRole);
        failure = runCleanupStep(failure, this::restoreSecureSettings);
        if (mMonitor != null) mMonitor.stop();
        mMonitor = null;
        mDisplays.clear();
        mRecordedSettings.clear();
        mPreviousHolder = null;
        mDeskState = null;
        mSetUpStarted = false;
        return failure;
    }

    private void removeLeftoverOverlays() {
        List<Integer> leftovers = getOverlayDisplayIds();
        String value = readGlobalSetting(OVERLAY_SETTING);
        if (leftovers.isEmpty() && value == null) return;
        Log.w(TAG, "Removing leftover overlay displays %s, setting=%s", leftovers, value);
        // A leftover display may have been added just now, with its home screen still starting.
        for (int id : leftovers) waitForHomeScreen(id);
        getDeskState().mRemovedDisplayIds.addAll(leftovers);
        runShellCommand("settings delete global " + OVERLAY_SETTING);
        waitForDisplaysGone(leftovers);
    }

    private void removeAllDisplays() {
        List<Integer> ids = new ArrayList<>();
        for (SimulatedDisplay display : mDisplays) ids.add(display.getDisplayId());
        ids.addAll(getOverlayDisplayIds());
        getDeskState().mRemovedDisplayIds.addAll(ids);
        mDisplays.clear();
        runShellCommand("settings delete global " + OVERLAY_SETTING);
        waitForDisplaysGone(ids);
    }

    /**
     * Puts the default display's desks back as they were at setup: removes every desk that was not
     * there, and re-activates the one that was active.
     *
     * <p>When a display that still has a window is removed, WM Shell moves the display's desk to
     * the default display and never deletes it (b/591866546).
     */
    private void restoreDesks() {
        DeskState state = getDeskState();
        Set<Integer> atSetup = state.mIdsAtSetup;

        // Shell moves a desk a moment after its display is gone. Until it lists no desk on the
        // removed displays, the read below could miss a desk that is about to move.
        List<Integer> gone = new ArrayList<>();
        for (int id : state.mRemovedDisplayIds) {
            // A display that is still there keeps its desk.
            if (getDisplayManager().getDisplay(id) == null) gone.add(id);
        }
        waitForNoDesksOn(gone);

        Set<Integer> listed;
        if (atSetup.isEmpty()) {
            listed = mWmShell.waitForDeskIds(Display.DEFAULT_DISPLAY);
        } else {
            listed = mWmShell.waitForDefaultDisplayDesks();
            if (listed.isEmpty()) {
                Log.w(TAG, "The default display lists no desks. Desks at setup: %s", atSetup);
            }
        }

        // One pass. Repeating until the list equals the one at setup would never end if Shell
        // makes a new default desk each time the last one is removed.
        Set<Integer> leaked = new TreeSet<>(listed);
        leaked.removeAll(atSetup);
        if (leaked.isEmpty()) return;

        List<String> outputs = new ArrayList<>();
        for (int id : leaked) {
            outputs.add(mWmShell.removeDesk(id));
        }
        waitFor(
                () -> {
                    Set<Integer> current = mWmShell.readDeskIdsOrThrow(Display.DEFAULT_DISPLAY);
                    Set<Integer> remaining = new TreeSet<>(leaked);
                    remaining.retainAll(current);
                    if (!remaining.isEmpty()) {
                        throw new CriteriaNotSatisfiedException(
                                "A removed display left desk(s) "
                                        + remaining
                                        + " on the default display and `wm shell desktopmode"
                                        + " removeDesk` did not remove them (b/591866546). Every"
                                        + " leaked desk makes each window transition larger,"
                                        + " until launches and moves on this device fail. Remove"
                                        + " them by hand:\n  adb shell wm shell desktopmode"
                                        + " removeDesk {id}     (once per id)\nDesks at setup: "
                                        + atSetup
                                        + ". Desks now: "
                                        + current
                                        + ". removeDesk output: \""
                                        + outputs
                                        + "\"");
                    }
                });

        // Removing the active desk leaves none active, and the windows of the desk that was
        // active at setup stay stopped until it is activated again.
        int original = state.mActiveAtSetup;
        if (original != WmShellWrapper.NO_ACTIVE_DESK
                && mWmShell.waitForActiveDeskId(Display.DEFAULT_DISPLAY)
                        == WmShellWrapper.NO_ACTIVE_DESK
                && mWmShell.waitForDeskIds(Display.DEFAULT_DISPLAY).contains(original)) {
            String output = mWmShell.activateDesk(original);
            waitFor(
                    () -> {
                        int active = mWmShell.readActiveDeskIdOrThrow(Display.DEFAULT_DISPLAY);
                        if (active != original) {
                            throw new CriteriaNotSatisfiedException(
                                    "Removed leaked desk(s) "
                                            + leaked
                                            + " from the default display, leaving no active desk,"
                                            + " and `wm shell desktopmode activateDesk "
                                            + original
                                            + "` did not restore desk "
                                            + original
                                            + " (b/591866546).\nActive desk now: "
                                            + active
                                            + ". activateDesk output: \""
                                            + output
                                            + "\"");
                        }
                    });
        }
        Log.w(
                TAG,
                "Removed desk(s) %s from the default display. A removed display left them there"
                        + " (b/591866546); any windows in them were closed. Desks at setup: %s",
                leaked,
                atSetup);
    }

    /**
     * Activates a desk that was on the default display at setup, if no desk is active there. Never
     * creates a desk.
     */
    private void ensureDefaultDisplayDeskActive() {
        DeskState state = getDeskState();
        // A desk that is still moving off a leftover display could become the active one.
        waitForNoDesksOn(new ArrayList<>(state.mRemovedDisplayIds));

        // Not the desk recorded at setup: removing leftover displays can change the active desk.
        if (mWmShell.waitForActiveDeskId(Display.DEFAULT_DISPLAY)
                != WmShellWrapper.NO_ACTIVE_DESK) {
            return;
        }

        TreeSet<Integer> candidates =
                new TreeSet<>(mWmShell.waitForDeskIds(Display.DEFAULT_DISPLAY));
        candidates.retainAll(state.mIdsAtSetup);
        if (candidates.isEmpty()) {
            Log.w(
                    TAG,
                    "The default display has no desk to activate. Activities may start fullscreen"
                            + " there, and then they can't be moved to another display.");
            return;
        }
        int target =
                candidates.contains(state.mActiveAtSetup)
                        ? state.mActiveAtSetup
                        : candidates.first();
        Log.w(TAG, "No desk is active on the default display; activating desk %d", target);
        String output = mWmShell.activateDesk(target);
        waitFor(
                () -> {
                    int active = mWmShell.readActiveDeskIdOrThrow(Display.DEFAULT_DISPLAY);
                    if (active != target) {
                        throw new CriteriaNotSatisfiedException(
                                "No desk was active on the default display, and `wm shell"
                                        + " desktopmode activateDesk "
                                        + target
                                        + "` did not activate desk "
                                        + target
                                        + ". Active desk now: "
                                        + active
                                        + ". activateDesk output: \""
                                        + output
                                        + "\"");
                    }
                });
    }

    /** Waits until WM Shell lists no desk on any of the displays, which must be gone. */
    private void waitForNoDesksOn(List<Integer> goneDisplayIds) {
        Set<Integer> atSetup = getDeskState().mIdsAtSetup;
        waitFor(
                () -> {
                    for (int id : goneDisplayIds) {
                        Set<Integer> left = mWmShell.readDeskIdsOrThrow(id);
                        if (!left.isEmpty()) {
                            throw new CriteriaNotSatisfiedException(
                                    "WM Shell still lists desk(s) "
                                            + left
                                            + " on display "
                                            + id
                                            + ", which no longer exists, so desks leaked by its"
                                            + " removal cannot be found (b/591866546). Check `adb"
                                            + " shell wm shell desktopmode getDeskIds 0` against"
                                            + " the desks at setup: "
                                            + atSetup);
                        }
                    }
                });
    }

    private void recordAndSetSecureSetting(String name, String value) {
        mRecordedSettings.put(name, readSecureSetting(name));
        runShellCommand("settings put --user " + mUserId + " secure " + name + " " + value);
        String readBack = readSecureSetting(name);
        if (!value.equals(readBack)) {
            throw new AssertionError(
                    "Failed to set secure setting "
                            + name
                            + " to "
                            + value
                            + ": it is "
                            + readBack);
        }
    }

    private void restoreSecureSettings() {
        List<String> names = new ArrayList<>(mRecordedSettings.keySet());
        Collections.reverse(names);
        List<String> failures = new ArrayList<>();
        for (String name : names) {
            String recorded = mRecordedSettings.get(name);
            if (recorded == null) {
                runShellCommand("settings delete --user " + mUserId + " secure " + name);
            } else {
                runShellCommand(
                        "settings put --user " + mUserId + " secure " + name + " " + recorded);
            }
            String readBack = readSecureSetting(name);
            if (!TextUtils.equals(recorded, readBack)) {
                failures.add(name + " is " + readBack + ", expected " + recorded);
            }
        }
        mRecordedSettings.clear();
        if (!failures.isEmpty()) {
            throw new AssertionError("Failed to restore secure settings: " + failures);
        }
    }

    private void grantBrowserRoleIfNeeded() {
        String holder = readBrowserRoleHolder();
        if (holder.equals(mAppPackage)) return;
        Log.i(TAG, "Granting the browser role to %s; the holder was \"%s\"", mAppPackage, holder);
        mPreviousHolder = holder;
        String output =
                runShellCommand(
                        "cmd role add-role-holder --user "
                                + mUserId
                                + " "
                                + BROWSER_ROLE
                                + " "
                                + mAppPackage
                                + " "
                                + DONT_KILL_APP_FLAG);
        waitFor(
                () -> {
                    String readBack = readBrowserRoleHolder();
                    if (!readBack.equals(mAppPackage)) {
                        throw new CriteriaNotSatisfiedException(
                                "Failed to grant the browser role to "
                                        + mAppPackage
                                        + " for user "
                                        + mUserId
                                        + ". Holder: \""
                                        + readBack
                                        + "\". Output: "
                                        + output);
                    }
                });
    }

    /**
     * Puts the previous role holder back. The app gives the role up first: adding another holder
     * while the app still holds this exclusive role makes the OS evict the app without
     * DONT_KILL_APP_FLAG, which can kill the test process.
     */
    private void restoreBrowserRole() {
        String previous = mPreviousHolder;
        if (previous == null) return;
        mPreviousHolder = null;
        runShellCommand(
                "cmd role remove-role-holder --user "
                        + mUserId
                        + " "
                        + BROWSER_ROLE
                        + " "
                        + mAppPackage
                        + " "
                        + DONT_KILL_APP_FLAG);
        // Adding a holder below is only safe once the app no longer holds the role.
        waitFor(
                () -> {
                    String readBack = readBrowserRoleHolder();
                    if (readBack.equals(mAppPackage)) {
                        throw new CriteriaNotSatisfiedException(
                                "Failed to remove the browser role from "
                                        + mAppPackage
                                        + ": the holder is \""
                                        + readBack
                                        + "\"");
                    }
                });
        if (!previous.isEmpty()) {
            runShellCommand(
                    "cmd role add-role-holder --user "
                            + mUserId
                            + " "
                            + BROWSER_ROLE
                            + " "
                            + previous
                            + " "
                            + DONT_KILL_APP_FLAG);
        }
        waitFor(
                () -> {
                    String readBack = readBrowserRoleHolder();
                    if (!readBack.equals(previous)) {
                        throw new CriteriaNotSatisfiedException(
                                "Failed to restore the browser role holder to \""
                                        + previous
                                        + "\": it is \""
                                        + readBack
                                        + "\"");
                    }
                });
    }

    /** The entries of the overlay setting for the displays in {@link #mDisplays}. */
    private List<String> getOverlayEntries() {
        List<String> entries = new ArrayList<>();
        for (SimulatedDisplay display : mDisplays) {
            entries.add(display.getSpec().toOverlaySetting(display.getUniqueId()));
        }
        return entries;
    }

    private void writeOverlaySetting(List<String> entries) {
        if (entries.isEmpty()) {
            runShellCommand("settings delete global " + OVERLAY_SETTING);
        } else {
            runShellCommand(
                    "settings put global "
                            + OVERLAY_SETTING
                            + " "
                            + TextUtils.join(DISPLAY_SEPARATOR, entries));
        }
    }

    /**
     * Waits until none of {@code displayIds}, nor any overlay display, is left.
     *
     * <p>{@link DisplayManager#getDisplay} stops returning a display as soon as the OS removes it,
     * but {@link DisplayManager#getDisplays()} lists it until this process receives the removal
     * event, so both are checked.
     */
    private void waitForDisplaysGone(List<Integer> displayIds) {
        DisplayManager displayManager = getDisplayManager();
        waitFor(
                () -> {
                    List<String> remaining = new ArrayList<>();
                    for (int id : displayIds) {
                        if (displayManager.getDisplay(id) != null) {
                            remaining.add(id + " in DisplayManager");
                        }
                        if (isInTopology(id)) remaining.add(id + " in the topology");
                        if (isListed(id)) remaining.add(id + " in DisplayManager.getDisplays()");
                    }
                    for (int id : getOverlayDisplayIds()) {
                        if (!displayIds.contains(id) && !isTrackedDisplay(id)) {
                            remaining.add("overlay " + id + " in DisplayManager");
                        }
                    }
                    if (!remaining.isEmpty()) {
                        throw new CriteriaNotSatisfiedException(
                                "Displays were not removed: " + remaining);
                    }
                });
    }

    /** Whether {@code displayId} is a display this rule added and has not removed. */
    private boolean isTrackedDisplay(int displayId) {
        for (SimulatedDisplay display : mDisplays) {
            if (display.getDisplayId() == displayId) return true;
        }
        return false;
    }

    /** Whether {@link DisplayManager#getDisplays()} still lists the display. */
    private boolean isListed(int displayId) {
        for (Display display : getDisplayManager().getDisplays()) {
            if (display.getDisplayId() == displayId) return true;
        }
        return false;
    }

    private List<Integer> getOverlayDisplayIds() {
        List<Integer> ids = new ArrayList<>();
        for (Display display : getDisplayManager().getDisplays()) {
            if (isOverlayDisplay(display)) ids.add(display.getDisplayId());
        }
        return ids;
    }

    private boolean isInTopology(int displayId) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.CINNAMON_BUN) return false;
        DisplayTopology topology = getDisplayManager().getDisplayTopology();
        return topology != null && topology.getAbsoluteBounds().indexOfKey(displayId) >= 0;
    }

    private String describeTopology() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.CINNAMON_BUN) return "unavailable";
        DisplayTopology topology = getDisplayManager().getDisplayTopology();
        return topology == null ? "null" : topology.getAbsoluteBounds().toString();
    }

    /** The browser role holder for the current user, or empty if nobody holds the role. */
    private String readBrowserRoleHolder() {
        return runShellCommand("cmd role get-role-holders --user " + mUserId + " " + BROWSER_ROLE);
    }

    private @Nullable String readSecureSetting(String name) {
        return toSettingValue(
                runShellCommand("settings get --user " + mUserId + " secure " + name));
    }

    private DeskState getDeskState() {
        DeskState state = mDeskState;
        if (state == null) throw new IllegalStateException("Not set up");
        return state;
    }

    private DisplayMonitor getMonitor() {
        DisplayMonitor monitor = mMonitor;
        if (monitor == null) throw new IllegalStateException("Not set up");
        return monitor;
    }

    private static boolean isDeviceSupported() {
        return Build.VERSION.SDK_INT >= Build.VERSION_CODES.CINNAMON_BUN
                && UiRestriction.isDesktopFreeform();
    }

    private static @Nullable Throwable runCleanupStep(@Nullable Throwable failure, Runnable step) {
        try {
            step.run();
        } catch (Throwable t) {
            if (failure == null) return t;
            failure.addSuppressed(t);
        }
        return failure;
    }

    /**
     * Waits until an application window (the home screen) appears on the new display.
     *
     * <p>Removing a display while that home activity is still being created crashes the launcher on
     * some images, and a second crash within a short time shows a crash dialog that blocks window
     * transitions on every display until it is dismissed.
     *
     * <p>Windows on other displays are read with {@link UiAutomation#getWindowsOnAllDisplays()},
     * which needs {@link AccessibilityServiceInfo#FLAG_RETRIEVE_INTERACTIVE_WINDOWS}; the flag is
     * set only for the wait. Not every image starts a home screen on an external display, so this
     * logs a warning instead of failing when none appears.
     */
    private static void waitForHomeScreen(int displayId) {
        UiAutomation uiAutomation = InstrumentationRegistry.getInstrumentation().getUiAutomation();
        AccessibilityServiceInfo info = uiAutomation.getServiceInfo();
        int originalFlags = info.flags;
        boolean setFlag =
                (originalFlags & AccessibilityServiceInfo.FLAG_RETRIEVE_INTERACTIVE_WINDOWS) == 0;
        if (setFlag) {
            info.flags = originalFlags | AccessibilityServiceInfo.FLAG_RETRIEVE_INTERACTIVE_WINDOWS;
            uiAutomation.setServiceInfo(info);
        }
        try {
            CriteriaHelper.pollInstrumentationThread(
                    () -> {
                        if (!hasApplicationWindow(uiAutomation, displayId)) {
                            throw new CriteriaNotSatisfiedException(
                                    "No home screen window on display " + displayId);
                        }
                    },
                    HOME_SCREEN_TIMEOUT_MS,
                    CHECK_INTERVAL_MS);
        } catch (CriteriaHelper.TimeoutException e) {
            Log.w(TAG, "No home screen window appeared on display %d; continuing", displayId);
        } finally {
            if (setFlag) {
                AccessibilityServiceInfo restored = uiAutomation.getServiceInfo();
                restored.flags = originalFlags;
                uiAutomation.setServiceInfo(restored);
            }
        }
    }

    private static boolean hasApplicationWindow(UiAutomation uiAutomation, int displayId) {
        SparseArray<List<AccessibilityWindowInfo>> windows = uiAutomation.getWindowsOnAllDisplays();
        List<AccessibilityWindowInfo> onDisplay = windows.get(displayId);
        if (onDisplay == null) return false;
        for (AccessibilityWindowInfo window : onDisplay) {
            if (window.getType() == AccessibilityWindowInfo.TYPE_APPLICATION) return true;
        }
        return false;
    }

    private static boolean isOverlayDisplay(Display display) {
        return display.getName().startsWith(OVERLAY_DISPLAY_NAME_PREFIX);
    }

    /** Whether the display is on, with non-zero metrics. */
    private static boolean isValid(Display display) {
        Display.Mode mode = display.getMode();
        return display.isValid()
                && display.getState() == Display.STATE_ON
                && mode.getPhysicalWidth() > 0
                && mode.getPhysicalHeight() > 0;
    }

    private static int readCurrentUser() {
        String output = runShellCommand("am get-current-user");
        try {
            return Integer.parseInt(output);
        } catch (NumberFormatException e) {
            throw new AssertionError("Unexpected output of am get-current-user: " + output, e);
        }
    }

    private static @Nullable String readGlobalSetting(String name) {
        return toSettingValue(runShellCommand("settings get global " + name));
    }

    /** The settings command prints "null" for an unset value. */
    private static @Nullable String toSettingValue(String output) {
        return "null".equals(output) ? null : output;
    }

    private static DisplayManager getDisplayManager() {
        return ContextUtils.getApplicationContext().getSystemService(DisplayManager.class);
    }

    static void waitFor(Runnable criteria) {
        CriteriaHelper.pollInstrumentationThread(criteria, WAIT_TIMEOUT_MS, CHECK_INTERVAL_MS);
    }

    /**
     * Runs {@code command} on the device through {@link UiAutomation#executeShellCommand}, blocks
     * until it closes stdout (normally when it exits), and returns its stdout with surrounding
     * whitespace removed. There is no timeout.
     *
     * <p>Only stdout comes back, so a caller that needs to know whether a command worked reads the
     * state back afterwards. The command is split on whitespace and not passed through a shell, so
     * shell arguments must not be quoted and cannot contain spaces.
     */
    private static String runShellCommand(String command) {
        Log.i(TAG, "Running: %s", command);
        UiAutomation uiAutomation = InstrumentationRegistry.getInstrumentation().getUiAutomation();
        ParcelFileDescriptor descriptor = uiAutomation.executeShellCommand(command);
        try (InputStream in = new ParcelFileDescriptor.AutoCloseInputStream(descriptor)) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buffer = new byte[4096];
            int count;
            while ((count = in.read(buffer)) != -1) {
                out.write(buffer, 0, count);
            }
            return out.toString(StandardCharsets.UTF_8.name()).trim();
        } catch (IOException e) {
            throw new UncheckedIOException("Failed to read the output of: " + command, e);
        }
    }
}
