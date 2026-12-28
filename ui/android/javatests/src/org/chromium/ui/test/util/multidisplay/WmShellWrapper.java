// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.test.util.multidisplay;

import android.view.Display;

import androidx.annotation.IntDef;

import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.CriteriaNotSatisfiedException;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeSet;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;
import java.util.function.Function;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Reads and changes the state of WM Shell, the part of SystemUI that manages desks, through shell
 * commands.
 *
 * <p>While SystemUI restarts, WM Shell doesn't answer and its commands print nothing.
 * getActiveDeskId otherwise always prints an id, or -1, even for a display that is gone, so empty
 * output from it means that WM Shell is not up. Empty output from getDeskIds means either that or
 * that the display has no desks.
 *
 * <p>The methods named {@code ...OrThrow} read once, and throw {@link
 * CriteriaNotSatisfiedException} if WM Shell is not up. The {@code waitFor...} methods poll, so
 * they must not be called from inside another wait: {@link CriteriaHelper} retries when an inner
 * wait times out.
 */
@NullMarked
final class WmShellWrapper {
    /** What getActiveDeskId prints when no desk is active. */
    static final int NO_ACTIVE_DESK = -1;

    private static final String DESK_COMMAND = "wm shell desktopmode ";

    static final String DUMP_COMMAND = "dumpsys activity service SystemUIService WMShell";

    /**
     * Unscaled time for the default display to list a desk. After SystemUI restarts, WM Shell
     * answers commands before it has restored the desks.
     */
    private static final long DESK_SETTLE_TIMEOUT_MS = 5000;

    private static final Pattern DISPLAY_ID_PATTERN = Pattern.compile("\\bdisplayId=(\\d+)");

    /** The first line of a desk in WM Shell's dump. */
    private static final Pattern DESK_ROOT_PATTERN = Pattern.compile("#(\\d+) visible=.*");

    private static final Pattern FOCUSED_DISPLAY_PATTERN =
            Pattern.compile("currentFocusedDisplayId=(-?\\d+)");

    private static final Pattern FOCUSED_TASK_PATTERN =
            Pattern.compile("Display #(\\d+): taskId=(\\d+) .*");

    /** The most characters of an unreadable desk command's output quoted in the failure. */
    private static final int MAX_QUOTED_OUTPUT_LENGTH = 200;

    /** A desk's root task, from WM Shell's dump. */
    static final class DeskRoot {
        int mDisplayId = Display.INVALID_DISPLAY;
        boolean mHasMinimizationRoot;

        @Override
        public String toString() {
            return "{display=" + mDisplayId + ", minimizationRoot=" + mHasMinimizationRoot + "}";
        }
    }

    /** The RootTaskDesksOrganizer section of WM Shell's dump. */
    static final class DeskRootsDump {
        /** Displays that WM Shell has asked for a desk root on, and not got it yet. */
        final Set<Integer> mPendingDisplayIds = new TreeSet<>();

        /** Desk roots by desk id. */
        final Map<Integer, DeskRoot> mRoots = new LinkedHashMap<>();

        @Override
        public String toString() {
            return "{roots=" + mRoots + ", pendingDisplays=" + mPendingDisplayIds + "}";
        }
    }

    /** The FocusTransitionObserver section of WM Shell's dump. */
    static final class FocusDump {
        /** The display that has the focus. */
        int mFocusedDisplayId = Display.INVALID_DISPLAY;

        /** The task focused on each display, by display id. */
        final Map<Integer, Integer> mFocusedTasks = new LinkedHashMap<>();

        @Override
        public String toString() {
            return "{focusedDisplay="
                    + mFocusedDisplayId
                    + ", focusedTaskByDisplay="
                    + mFocusedTasks
                    + "}";
        }
    }

    /** What WM Shell's records say about the desks on a new display. */
    @IntDef({
        DeskHealth.SHELL_DOWN,
        DeskHealth.UNREADABLE,
        DeskHealth.GHOST,
        DeskHealth.WARMING,
        DeskHealth.READY
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface DeskHealth {
        /** WM Shell is not up, so there are no records. */
        int SHELL_DOWN = 0;

        /** WM Shell is up, but the dump has no readable section on desks. */
        int UNREADABLE = 1;

        /** A desk is listed but its root task is gone, so moving a window to it crashes. */
        int GHOST = 2;

        /** Desks are still being set up. */
        int WARMING = 3;

        int READY = 4;
    }

    /** Runs a command and returns its output. */
    private final Function<String, String> mShell;

    /**
     * @param shell Runs a command and returns its output.
     */
    WmShellWrapper(Function<String, String> shell) {
        mShell = shell;
    }

    /**
     * Reads the desks WM Shell lists on a display once. Empty if it has none, or is gone.
     *
     * @throws CriteriaNotSatisfiedException if WM Shell is not up.
     */
    Set<Integer> readDeskIdsOrThrow(int displayId) {
        readActiveDeskIdOrThrow(displayId);
        String command = DESK_COMMAND + "getDeskIds " + displayId;
        Set<Integer> ids = parseDeskIds(command, mShell.apply(command));
        // WM Shell may have gone down since the check above.
        if (ids.isEmpty()) readActiveDeskIdOrThrow(displayId);
        return ids;
    }

    /**
     * Reads the active desk on a display once. NO_ACTIVE_DESK if none is, or the display is gone.
     *
     * @throws CriteriaNotSatisfiedException if WM Shell is not up.
     */
    int readActiveDeskIdOrThrow(int displayId) {
        String command = DESK_COMMAND + "getActiveDeskId " + displayId;
        String output = mShell.apply(command);
        if (output.trim().isEmpty()) {
            throw new CriteriaNotSatisfiedException(
                    "WM Shell is not up: `" + command + "` printed nothing");
        }
        return parseActiveDeskId(command, output);
    }

    /** Waits until WM Shell is up, and returns the desks on a display. */
    Set<Integer> waitForDeskIds(int displayId) {
        AtomicReference<Set<Integer>> ids = new AtomicReference<>(Collections.emptySet());
        SimulatedDisplayRule.waitFor(() -> ids.set(readDeskIdsOrThrow(displayId)));
        return ids.get();
    }

    /** Waits until WM Shell is up, and returns the active desk on a display. */
    int waitForActiveDeskId(int displayId) {
        AtomicInteger id = new AtomicInteger(NO_ACTIVE_DESK);
        SimulatedDisplayRule.waitFor(() -> id.set(readActiveDeskIdOrThrow(displayId)));
        return id.get();
    }

    /**
     * Waits until WM Shell is up, gives the default display {@link #DESK_SETTLE_TIMEOUT_MS} to list
     * a desk, and returns the desks. Empty if it still has none.
     */
    Set<Integer> waitForDefaultDisplayDesks() {
        // First, so that the time WM Shell takes to start doesn't count towards the timeout below.
        waitForActiveDeskId(Display.DEFAULT_DISPLAY);
        AtomicReference<Set<Integer>> ids = new AtomicReference<>(Collections.emptySet());
        try {
            CriteriaHelper.pollInstrumentationThread(
                    () -> {
                        Set<Integer> current = readDeskIdsOrThrow(Display.DEFAULT_DISPLAY);
                        if (current.isEmpty()) {
                            throw new CriteriaNotSatisfiedException(
                                    "WM Shell lists no desks on the default display");
                        }
                        ids.set(current);
                    },
                    DESK_SETTLE_TIMEOUT_MS,
                    SimulatedDisplayRule.CHECK_INTERVAL_MS);
        } catch (CriteriaHelper.TimeoutException e) {
            // WM Shell may have gone down again, which must not pass for having no desks.
            return waitForDeskIds(Display.DEFAULT_DISPLAY);
        }
        return ids.get();
    }

    /** Asks WM Shell to activate a desk, without waiting for it. Returns the command's output. */
    String activateDesk(int deskId) {
        return mShell.apply(DESK_COMMAND + "activateDesk " + deskId).trim();
    }

    /** Asks WM Shell to remove a desk, without waiting for it. Returns the command's output. */
    String removeDesk(int deskId) {
        return mShell.apply(DESK_COMMAND + "removeDesk " + deskId).trim();
    }

    /** Reads WM Shell's records of desks once. See {@link #parseDeskRoots}. */
    @Nullable DeskRootsDump readDeskRoots() {
        return parseDeskRoots(mShell.apply(DUMP_COMMAND));
    }

    /** Parses the output of getDeskIds: ids separated by commas or whitespace, or nothing. */
    static Set<Integer> parseDeskIds(String command, String output) {
        Set<Integer> ids = new TreeSet<>();
        try {
            for (String id : output.trim().split("[,\\s]+")) {
                if (!id.isEmpty()) ids.add(Integer.parseInt(id));
            }
        } catch (NumberFormatException e) {
            throw new AssertionError(unreadableDesksMessage(command, output), e);
        }
        return ids;
    }

    /** Parses the output of getActiveDeskId: an id, or NO_ACTIVE_DESK. */
    static int parseActiveDeskId(String command, String output) {
        try {
            return Integer.parseInt(output.trim());
        } catch (NumberFormatException e) {
            throw new AssertionError(unreadableDesksMessage(command, output), e);
        }
    }

    /** Compares the desks WM Shell lists on a new display with the root tasks in its dump. */
    static @DeskHealth int checkDesks(
            int displayId, Set<Integer> deskIds, @Nullable DeskRootsDump dump) {
        if (dump == null) return DeskHealth.UNREADABLE;
        boolean allMinimizationRootsExist = true;
        for (int deskId : deskIds) {
            DeskRoot root = dump.mRoots.get(deskId);
            if (root == null || root.mDisplayId != displayId) return DeskHealth.GHOST;
            allMinimizationRootsExist &= root.mHasMinimizationRoot;
        }
        if (deskIds.isEmpty()
                || dump.mPendingDisplayIds.contains(displayId)
                || !allMinimizationRootsExist) {
            return DeskHealth.WARMING;
        }
        return DeskHealth.READY;
    }

    /**
     * Parses the RootTaskDesksOrganizer section of WM Shell's dump. Returns null if the section is
     * missing, as it is while SystemUI restarts, or is not in the format expected.
     */
    static @Nullable DeskRootsDump parseDeskRoots(String dump) {
        List<String> section = findDumpSection(dump, "RootTaskDesksOrganizer");
        if (section == null) return null;
        DeskRootsDump result = new DeskRootsDump();
        boolean inDeskRoots = false;
        DeskRoot root = null;
        for (String line : section) {
            if (!inDeskRoots) {
                if (line.startsWith("createDeskRootRequests=")) {
                    Matcher matcher = DISPLAY_ID_PATTERN.matcher(line);
                    while (matcher.find()) {
                        result.mPendingDisplayIds.add(Integer.parseInt(matcher.group(1)));
                    }
                }
                inDeskRoots = line.equals("Desk Roots:");
                continue;
            }
            Matcher deskMatcher = DESK_ROOT_PATTERN.matcher(line);
            if (deskMatcher.matches()) {
                root = new DeskRoot();
                result.mRoots.put(Integer.parseInt(deskMatcher.group(1)), root);
                continue;
            }
            if (root == null) continue;
            Matcher displayMatcher = DISPLAY_ID_PATTERN.matcher(line);
            if (displayMatcher.matches()) {
                root.mDisplayId = Integer.parseInt(displayMatcher.group(1));
            } else if (line.equals("minimization root:")) {
                root.mHasMinimizationRoot = true;
            } else if (line.equals("rootId=null")) {
                // How some versions print a missing minimization root.
                root.mHasMinimizationRoot = false;
            }
        }
        if (!inDeskRoots) return null;
        for (DeskRoot parsed : result.mRoots.values()) {
            // Without its display, every desk would look like a ghost.
            if (parsed.mDisplayId == Display.INVALID_DISPLAY) return null;
        }
        return result;
    }

    /**
     * Parses the FocusTransitionObserver section of WM Shell's dump. Returns null if the section is
     * missing, as it is while SystemUI restarts, or is not in the format expected.
     */
    static @Nullable FocusDump parseFocus(String dump) {
        List<String> section = findDumpSection(dump, "FocusTransitionObserver:");
        if (section == null) return null;
        FocusDump result = new FocusDump();
        boolean hasFocusedDisplay = false;
        for (String line : section) {
            Matcher displayMatcher = FOCUSED_DISPLAY_PATTERN.matcher(line);
            if (displayMatcher.matches()) {
                result.mFocusedDisplayId = Integer.parseInt(displayMatcher.group(1));
                hasFocusedDisplay = true;
                continue;
            }
            Matcher taskMatcher = FOCUSED_TASK_PATTERN.matcher(line);
            if (taskMatcher.matches()) {
                result.mFocusedTasks.put(
                        Integer.parseInt(taskMatcher.group(1)),
                        Integer.parseInt(taskMatcher.group(2)));
            }
        }
        return hasFocusedDisplay ? result : null;
    }

    /**
     * Returns why WM Shell does not consider a task on a display to have the global focus, or null
     * if it does.
     */
    static @Nullable String findGlobalFocusPendingReason(
            int displayId, int taskId, FocusDump focus) {
        if (focus.mFocusedDisplayId != displayId) {
            return "display " + displayId + " is not the focused display";
        }
        Integer focusedTask = focus.mFocusedTasks.get(displayId);
        if (focusedTask == null || focusedTask != taskId) {
            return "task " + taskId + " is not the focused task on display " + displayId;
        }
        return null;
    }

    /**
     * Reads which display WM Shell considers focused.
     *
     * @throws CriteriaNotSatisfiedException if WM Shell's dump does not show the focus.
     */
    int readFocusedDisplayOrThrow() {
        FocusDump focus = parseFocus(mShell.apply(DUMP_COMMAND));
        if (focus == null) {
            throw new CriteriaNotSatisfiedException(
                    "`" + DUMP_COMMAND + "` does not show the focus");
        }
        return focus.mFocusedDisplayId;
    }

    /**
     * Returns whether WM Shell's dump shows that it has received every transition that
     * WindowManager has requested. False if the dump does not say.
     */
    static boolean hasNoPendingTransitions(String dump) {
        List<String> section = findDumpSection(dump, "Pending Transitions:");
        return section != null && !section.isEmpty() && section.get(0).equals("none");
    }

    /** Waits until WM Shell has received every transition that WindowManager has requested. */
    void waitForNoPendingTransitions() {
        SimulatedDisplayRule.waitFor(
                () -> {
                    if (!hasNoPendingTransitions(mShell.apply(DUMP_COMMAND))) {
                        throw new CriteriaNotSatisfiedException(
                                "WM Shell is still waiting for a transition");
                    }
                });
    }

    /** Waits until WM Shell considers a task on a display to have the global focus. */
    void waitForGlobalFocus(int displayId, int taskId) {
        SimulatedDisplayRule.waitFor(
                () -> {
                    FocusDump focus = parseFocus(mShell.apply(DUMP_COMMAND));
                    String pendingReason =
                            focus == null
                                    ? "`" + DUMP_COMMAND + "` does not show the focus"
                                    : findGlobalFocusPendingReason(displayId, taskId, focus);
                    if (pendingReason != null) {
                        throw new CriteriaNotSatisfiedException(
                                "Task "
                                        + taskId
                                        + " did not get the focus: "
                                        + pendingReason
                                        + ". Focus: "
                                        + focus);
                    }
                });
    }

    /**
     * Returns the lines of the first section of {@code dump} with the given header, trimmed, or
     * null if there is none.
     *
     * <p>WM Shell prints a blank line after every section. Indentation can't be used to find the
     * end: the OS indents the whole dump by 4 spaces, but leaves that out on a line if one of its
     * reads happened to end just before that line's preceding newline (see TransferPipe).
     *
     * <p>WM Shell's dump repeats some sections once per desk, and can be megabytes long, so this
     * reads no further than the end of the first one.
     */
    private static @Nullable List<String> findDumpSection(String dump, String header) {
        List<String> section = null;
        int start = 0;
        while (start < dump.length()) {
            int end = dump.indexOf('\n', start);
            if (end == -1) end = dump.length();
            String line = dump.substring(start, end).trim();
            start = end + 1;
            if (section == null) {
                if (line.equals(header)) section = new ArrayList<>();
            } else if (line.isEmpty()) {
                break;
            } else {
                section.add(line);
            }
        }
        return section;
    }

    private static String unreadableDesksMessage(String command, String output) {
        String quoted =
                output.length() > MAX_QUOTED_OUTPUT_LENGTH
                        ? output.substring(0, MAX_QUOTED_OUTPUT_LENGTH)
                        : output;
        return "SimulatedDisplayRule cannot read WM Shell's desks. It needs them to remove desks"
                + " that a removed display leaves behind (b/591866546). Command: `"
                + command
                + "`.\nOutput: \""
                + quoted
                + "\"";
    }
}
