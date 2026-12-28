// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.test.util.multidisplay;

import android.view.Display;

import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.CriteriaNotSatisfiedException;
import org.chromium.build.annotations.NullMarked;

import java.util.Collections;
import java.util.Set;
import java.util.TreeSet;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;
import java.util.function.Function;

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

    /**
     * Unscaled time for the default display to list a desk. After SystemUI restarts, WM Shell
     * answers commands before it has restored the desks.
     */
    private static final long DESK_SETTLE_TIMEOUT_MS = 5000;

    /** The most characters of an unreadable desk command's output quoted in the failure. */
    private static final int MAX_QUOTED_OUTPUT_LENGTH = 200;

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
