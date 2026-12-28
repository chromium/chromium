// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.test.util.multidisplay;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.CriteriaNotSatisfiedException;
import org.chromium.ui.test.util.multidisplay.WmShellWrapper.DeskHealth;
import org.chromium.ui.test.util.multidisplay.WmShellWrapper.DeskRootsDump;
import org.chromium.ui.test.util.multidisplay.WmShellWrapper.FocusDump;

import java.util.Arrays;
import java.util.Iterator;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.function.Function;

/** Unit tests for {@link WmShellWrapper}. */
@RunWith(BaseRobolectricTestRunner.class)
public class WmShellWrapperTest {
    private static final int DISPLAY_ID = 7;
    private static final int TASK_ID = 91;
    private static final String ACTIVE_COMMAND = "wm shell desktopmode getActiveDeskId 7";
    private static final String LIST_COMMAND = "wm shell desktopmode getDeskIds 7";

    /**
     * An excerpt of WM Shell's dump on an Android 17 desktop device, with the desks changed to
     * cover the cases below: #7 on display 0, and #1000080 on display 7, which has no minimization
     * root yet. As in a real dump, the section appears again under ShellTaskOrganizer.
     */
    private static final String DUMP =
            """
            SERVICE com.android.systemui/.SystemUIService 2866efe pid=1340 user=0
              Client:
                RecentTasksController
                 mListener=com.android.wm.shell.recents.RecentTasksController
                Tasks:
                  Desk ID= 7, Desk Display ID=0, Tasks=[], Type=DESK, Minimized Task IDs=[]

                RootTaskDesksOrganizer
                  launchAdjacentEnabled=false
                  createDeskRootRequests=[]
                  removeDeskRootRequests=[]
                  numOfDeskRoots=2
                  Desk Roots:
                    #7 visible=true
                      displayId=0
                      winMode=freeform
                      isLaunchRootRequested=true
                      children=[83, 88]
                      userId=10
                      isClaimed=true
                      minimization root:
                        rootId=8
                        winMode=freeform
                        children=[90]
                    #1000080 visible=false
                      displayId=7
                      winMode=freeform
                      isLaunchRootRequested=false
                      children=[]
                      userId=10
                      isClaimed=true
                      minimization root=null

                ShellController
                  displayId=99
                  #55 visible=true
                ShellTaskOrganizer
                  #1295 taskId#8
                    RootTaskDesksOrganizer
                      Desk Roots:
                        #66 visible=true
                          displayId=0
            """;

    private static final String FOCUS_DUMP =
            """
            SERVICE com.android.systemui/.SystemUIService 2866efe pid=1340 user=0
              Client:
                FocusTransitionObserver:
                    currentFocusedDisplayId=7
                    currentFocusedTaskOnDisplay:
                        Display #0: taskId=83 topActivity=ComponentInfo{org.chromium.chrome/.Main}
                        Display #7: taskId=91 topActivity=null

                OneHandedController
                    Display #9: taskId=99 topActivity=null
            """;

    /** FOCUS_DUMP with the focus on display 0. */
    private static final String UNFOCUSED_DISPLAY_DUMP =
            FOCUS_DUMP.replace("currentFocusedDisplayId=7", "currentFocusedDisplayId=0");

    /** DUMP with the minimization root of desk #1000080 created. */
    private static final String READY_DUMP =
            DUMP.replace(
                    "minimization root=null", "minimization root:\n            rootId=1000081");

    /** A create request, as WM Shell prints it, for display 7. */
    private static final String PENDING_REQUESTS =
            "createDeskRootRequests=[CreateDeskRequest(deskId=1000090, displayId=7, userId=10,"
                    + " onCreateCallback=com.android.wm.shell.Callback@1f, isWarmupRequest=false)]";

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

    @Test
    public void parseDeskRoots_readsFirstSectionOnly() {
        DeskRootsDump dump = WmShellWrapper.parseDeskRoots(DUMP);

        assertNotNull(dump);
        assertEquals(Set.of(7, 1000080), dump.mRoots.keySet());
        assertEquals(0, dump.mRoots.get(7).mDisplayId);
        assertTrue(dump.mRoots.get(7).mHasMinimizationRoot);
        assertEquals(7, dump.mRoots.get(1000080).mDisplayId);
        assertFalse(dump.mRoots.get(1000080).mHasMinimizationRoot);
        assertEquals(Set.of(), dump.mPendingDisplayIds);
    }

    @Test
    public void parseDeskRoots_lineWithoutIndentation() {
        // The OS sometimes leaves out the 4 spaces it indents the dump by.
        String deskOutdented = DUMP.replace("        #1000080", "    #1000080");
        String headerOutdented =
                DUMP.replaceFirst("    RootTaskDesksOrganizer", "RootTaskDesksOrganizer");
        assertNotEquals(DUMP, deskOutdented);
        assertNotEquals(DUMP, headerOutdented);

        for (String text : List.of(deskOutdented, headerOutdented)) {
            DeskRootsDump dump = WmShellWrapper.parseDeskRoots(text);

            assertNotNull(dump);
            assertEquals(Set.of(7, 1000080), dump.mRoots.keySet());
            assertEquals(0, dump.mRoots.get(7).mDisplayId);
            assertEquals(7, dump.mRoots.get(1000080).mDisplayId);
        }
    }

    @Test
    public void parseDeskRoots_nullMinimizationRootId_isNoMinimizationRoot() {
        // How some versions of WM Shell print a missing minimization root.
        DeskRootsDump dump = WmShellWrapper.parseDeskRoots(DUMP.replace("rootId=8", "rootId=null"));

        assertNotNull(dump);
        assertFalse(dump.mRoots.get(7).mHasMinimizationRoot);
    }

    @Test
    public void parseDeskRoots_pendingRequest() {
        DeskRootsDump dump =
                WmShellWrapper.parseDeskRoots(
                        DUMP.replace("createDeskRootRequests=[]", PENDING_REQUESTS));

        assertNotNull(dump);
        assertEquals(Set.of(7), dump.mPendingDisplayIds);
    }

    @Test
    public void parseDeskRoots_noDesks() {
        DeskRootsDump dump =
                WmShellWrapper.parseDeskRoots(
                        "RootTaskDesksOrganizer\n  createDeskRootRequests=[]\n  Desk Roots:\n");

        assertNotNull(dump);
        assertEquals(Set.of(), dump.mRoots.keySet());
    }

    @Test
    public void parseDeskRoots_unreadable_isNull() {
        assertNull(WmShellWrapper.parseDeskRoots(""));
        assertNull(WmShellWrapper.parseDeskRoots("No services match: SystemUIService"));
        assertNull(
                WmShellWrapper.parseDeskRoots(
                        "SERVICE com.android.systemui/.SystemUIService 2866efe pid=(not running)"));
        assertNull(
                "The section has no desk roots",
                WmShellWrapper.parseDeskRoots(DUMP.replace("Desk Roots:", "Roots:")));
        assertNull(
                "The desks have no display",
                WmShellWrapper.parseDeskRoots(DUMP.replace("displayId=", "display=")));
    }

    @Test
    public void checkDesks_noDump_isUnreadable() {
        assertEquals(
                DeskHealth.UNREADABLE,
                WmShellWrapper.checkDesks(DISPLAY_ID, Set.of(1000080), null));
    }

    @Test
    public void checkDesks_listedDeskWithoutRoot_isGhost() {
        assertEquals(DeskHealth.GHOST, checkDesks(Set.of(1000080, 1000099), READY_DUMP));
    }

    @Test
    public void checkDesks_listedDeskWithRootOnOtherDisplay_isGhost() {
        assertEquals(DeskHealth.GHOST, checkDesks(Set.of(7), READY_DUMP));
    }

    @Test
    public void checkDesks_ghostWithPendingRequest_isGhost() {
        assertEquals(
                DeskHealth.GHOST,
                checkDesks(
                        Set.of(1000099),
                        READY_DUMP.replace("createDeskRootRequests=[]", PENDING_REQUESTS)));
    }

    @Test
    public void checkDesks_noDesksListed_isWarming() {
        assertEquals(DeskHealth.WARMING, checkDesks(Set.of(), READY_DUMP));
    }

    @Test
    public void checkDesks_pendingRequest_isWarming() {
        assertEquals(
                DeskHealth.WARMING,
                checkDesks(
                        Set.of(1000080),
                        READY_DUMP.replace("createDeskRootRequests=[]", PENDING_REQUESTS)));
    }

    @Test
    public void checkDesks_noMinimizationRoot_isWarming() {
        assertEquals(DeskHealth.WARMING, checkDesks(Set.of(1000080), DUMP));
    }

    @Test
    public void checkDesks_allRootsExist_isReady() {
        assertEquals(DeskHealth.READY, checkDesks(Set.of(1000080), READY_DUMP));
    }

    @Test
    public void parseFocus_severalDisplays() {
        FocusDump focus = WmShellWrapper.parseFocus(FOCUS_DUMP);

        assertNotNull(focus);
        assertEquals(7, focus.mFocusedDisplayId);
        assertEquals(Map.of(0, 83, 7, 91), focus.mFocusedTasks);
    }

    @Test
    public void parseFocus_noFocusedTask() {
        FocusDump focus =
                WmShellWrapper.parseFocus(
                        """
                        FocusTransitionObserver:
                            currentFocusedDisplayId=-1
                            currentFocusedTaskOnDisplay:
                        """);

        assertNotNull(focus);
        assertEquals(-1, focus.mFocusedDisplayId);
        assertEquals(Map.of(), focus.mFocusedTasks);
    }

    @Test
    public void parseFocus_unreadable_isNull() {
        assertNull(WmShellWrapper.parseFocus(DUMP));
        assertNull(
                "The section has no focused display",
                WmShellWrapper.parseFocus(
                        FOCUS_DUMP.replace("currentFocusedDisplayId", "focusedDisplay")));
    }

    @Test
    public void findGlobalFocusPendingReason_focused_isNull() {
        assertNull(findGlobalFocusPendingReason(FOCUS_DUMP));
    }

    @Test
    public void findGlobalFocusPendingReason_otherDisplayFocused() {
        assertPendingBecause(
                "not the focused display", findGlobalFocusPendingReason(UNFOCUSED_DISPLAY_DUMP));
    }

    @Test
    public void findGlobalFocusPendingReason_otherTaskFocused() {
        assertPendingBecause(
                "not the focused task",
                findGlobalFocusPendingReason(
                        FOCUS_DUMP.replace("Display #7: taskId=91", "Display #7: taskId=90")));
    }

    @Test
    public void hasNoPendingTransitions() {
        String dump =
                """
                    ShellTransitions
                    Observers:
                    Pending Transitions:
                      none
                    Ready-during-sync Transitions:
                      none
                """;

        assertTrue(WmShellWrapper.hasNoPendingTransitions(dump));
        assertFalse(
                WmShellWrapper.hasNoPendingTransitions(
                        dump.replaceFirst("none", "token=android.os.BinderProxy@a9ed8")));
        assertFalse(
                "The dump does not list transitions", WmShellWrapper.hasNoPendingTransitions(DUMP));
    }

    private static String findGlobalFocusPendingReason(String focus) {
        return WmShellWrapper.findGlobalFocusPendingReason(
                DISPLAY_ID, TASK_ID, WmShellWrapper.parseFocus(focus));
    }

    private static void assertPendingBecause(String expected, String reason) {
        assertNotNull("The focus should be pending", reason);
        assertTrue(reason, reason.contains(expected));
    }

    private static @DeskHealth int checkDesks(Set<Integer> deskIds, String dump) {
        return WmShellWrapper.checkDesks(DISPLAY_ID, deskIds, WmShellWrapper.parseDeskRoots(dump));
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
