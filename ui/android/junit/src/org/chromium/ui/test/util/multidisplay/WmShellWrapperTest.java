// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.test.util.multidisplay;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.CriteriaNotSatisfiedException;

import java.util.Arrays;
import java.util.Iterator;
import java.util.Set;
import java.util.function.Function;

/** Unit tests for {@link WmShellWrapper}. */
@RunWith(BaseRobolectricTestRunner.class)
public class WmShellWrapperTest {
    private static final int DISPLAY_ID = 7;
    private static final String ACTIVE_COMMAND = "wm shell desktopmode getActiveDeskId 7";
    private static final String LIST_COMMAND = "wm shell desktopmode getDeskIds 7";

    @Test
    public void parseActiveDeskId_id() {
        assertEquals(1000002, WmShellWrapper.parseActiveDeskId(ACTIVE_COMMAND, "  1000002\n"));
    }

    @Test
    public void parseActiveDeskId_noActiveDesk() {
        assertEquals(-1, WmShellWrapper.parseActiveDeskId(ACTIVE_COMMAND, "-1"));
    }

    @Test
    public void parseActiveDeskId_notANumber_throwsWithCommandAndOutput() {
        AssertionError error =
                assertThrows(
                        AssertionError.class,
                        () -> WmShellWrapper.parseActiveDeskId(ACTIVE_COMMAND, "Invalid command"));

        assertTrue(error.getMessage(), error.getMessage().contains(ACTIVE_COMMAND));
        assertTrue(error.getMessage(), error.getMessage().contains("Invalid command"));
    }

    @Test
    public void parseDeskIds_empty() {
        assertEquals(Set.of(), WmShellWrapper.parseDeskIds(LIST_COMMAND, "\n"));
    }

    @Test
    public void parseDeskIds_oneId() {
        assertEquals(Set.of(5), WmShellWrapper.parseDeskIds(LIST_COMMAND, "5"));
    }

    @Test
    public void parseDeskIds_severalIds() {
        assertEquals(
                Set.of(5, 1000002, 1000080),
                WmShellWrapper.parseDeskIds(LIST_COMMAND, "  5,1000002, 1000080\n"));
    }

    @Test
    public void parseDeskIds_notANumber_throwsWithCommandAndOutput() {
        AssertionError error =
                assertThrows(
                        AssertionError.class,
                        () -> WmShellWrapper.parseDeskIds(LIST_COMMAND, "Invalid command"));

        assertTrue(error.getMessage(), error.getMessage().contains(LIST_COMMAND));
        assertTrue(error.getMessage(), error.getMessage().contains("Invalid command"));
    }

    @Test
    public void readActiveDeskIdOrThrow_emptyOutput_isNotReady() {
        WmShellWrapper wmShell = new WmShellWrapper(createScriptedShell(ACTIVE_COMMAND, ""));

        assertThrows(
                CriteriaNotSatisfiedException.class,
                () -> wmShell.readActiveDeskIdOrThrow(DISPLAY_ID));
    }

    @Test
    public void readActiveDeskIdOrThrow_unreadableOutput_isAnError() {
        WmShellWrapper wmShell =
                new WmShellWrapper(
                        createScriptedShell(ACTIVE_COMMAND, "Invalid command: getActiveDeskId"));

        assertThrows(AssertionError.class, () -> wmShell.readActiveDeskIdOrThrow(DISPLAY_ID));
    }

    @Test
    public void readDeskIdsOrThrow_noDesksWithShellUp_isEmpty() {
        WmShellWrapper wmShell =
                new WmShellWrapper(
                        createScriptedShell(
                                ACTIVE_COMMAND, "-1", LIST_COMMAND, "", ACTIVE_COMMAND, "-1"));

        assertEquals(Set.of(), wmShell.readDeskIdsOrThrow(DISPLAY_ID));
    }

    @Test
    public void readDeskIdsOrThrow_shellDownBefore_isNotReady() {
        WmShellWrapper wmShell = new WmShellWrapper(createScriptedShell(ACTIVE_COMMAND, ""));

        assertThrows(
                CriteriaNotSatisfiedException.class, () -> wmShell.readDeskIdsOrThrow(DISPLAY_ID));
    }

    @Test
    public void readDeskIdsOrThrow_shellDownAfter_isNotReady() {
        WmShellWrapper wmShell =
                new WmShellWrapper(
                        createScriptedShell(
                                ACTIVE_COMMAND, "-1", LIST_COMMAND, "", ACTIVE_COMMAND, ""));

        assertThrows(
                CriteriaNotSatisfiedException.class, () -> wmShell.readDeskIdsOrThrow(DISPLAY_ID));
    }

    @Test
    public void readDeskIdsOrThrow_desks_areReturned() {
        WmShellWrapper wmShell =
                new WmShellWrapper(createScriptedShell(ACTIVE_COMMAND, "5", LIST_COMMAND, "5,6"));

        assertEquals(Set.of(5, 6), wmShell.readDeskIdsOrThrow(DISPLAY_ID));
    }

    /**
     * Returns a shell that expects the given commands, in order, and answers each with the output
     * that follows it.
     */
    private static Function<String, String> createScriptedShell(String... commandsAndOutputs) {
        Iterator<String> script = Arrays.asList(commandsAndOutputs).iterator();
        return command -> {
            assertTrue("Unexpected command: " + command, script.hasNext());
            assertEquals(script.next(), command);
            return script.next();
        };
    }
}
