// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.view.DragEvent;
import android.view.View;

import androidx.test.filters.LargeTest;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.Restriction;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.dragdrop.ChromeTabbedOnDragListener;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.layouts.LayoutTestUtils;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.multiwindow.MultiWindowTestHelper;
import org.chromium.chrome.browser.ntp.NewTabPage;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tasks.tab_management.TabDragHandlerBase;
import org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.ui.dragdrop.DragDropGlobalState;
import org.chromium.ui.dragdrop.DragDropMetricUtils.DragDropResult;
import org.chromium.ui.dragdrop.DragDropMetricUtils.DragDropType;

import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/**
 * Integration tests for dragging tabs, tab groups, and multi-tab selections out of a Tab Strip and
 * dropping them onto the {@code CompositorViewHolder} of a Chrome window via {@link
 * ChromeTabbedOnDragListener}.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@DoNotBatch(reason = "This test suite tests multi-window instances.")
@Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
public class TabStripToContentDragDropTest extends TabStripDragDropTestBase {
    private static final class DragType {
        static final DragType TAB = new DragType(MimeTypeUtils.CHROME_MIMETYPE_TAB, "Tab");
        static final DragType TAB_IN_GROUP = new DragType(MimeTypeUtils.CHROME_MIMETYPE_TAB, "Tab");
        static final DragType TAB_GROUP =
                new DragType(MimeTypeUtils.CHROME_MIMETYPE_TAB_GROUP, "TabGroup");
        static final DragType MULTI_TAB =
                new DragType(MimeTypeUtils.CHROME_MIMETYPE_MULTI_TAB, "MultiTab");

        final String mMimeType;
        final String mSelectionType;

        private DragType(String mimeType, String selectionType) {
            mMimeType = mimeType;
            mSelectionType = selectionType;
        }
    }

    private static class DragSession {
        final List<Integer> mDraggedTabIds;
        final @Nullable TabGroupId mSourceGroupId;

        DragSession(List<Integer> draggedTabIds, @Nullable TabGroupId sourceGroupId) {
            mDraggedTabIds = draggedTabIds;
            mSourceGroupId = sourceGroupId;
        }
    }

    private static class DropDispatchResult {
        final ChromeTabbedOnDragListener mListener;
        final boolean mDropHandled;

        DropDispatchResult(ChromeTabbedOnDragListener listener, boolean dropHandled) {
            mListener = listener;
            mDropHandled = dropHandled;
        }
    }

    // Order places TAB before TAB_GROUP so TAB drags an ungrouped tab before tabs 0 and 1 merge.
    private static final DragType[] REJECTION_DRAG_TYPES = {
        DragType.TAB, DragType.MULTI_TAB, DragType.TAB_GROUP
    };

    // ============================================================================================
    // Group 1: ACTION_DROP in Tab Switcher (Hub) Rejected
    // ============================================================================================

    @Test
    @LargeTest
    public void testOnDrag_ActionDrop_TabSwitcher() {
        ChromeTabbedActivity activity = setupSourceWindow(/* additionalTabs= */ 1);
        int initialTabCount =
                ThreadUtils.runOnUiThreadBlocking(() -> activity.getCurrentTabModel().getCount());

        LayoutTestUtils.startShowingAndWaitForLayout(
                activity.getLayoutManager(), LayoutType.HUB, /* animate= */ false);

        for (DragType dragType : REJECTION_DRAG_TYPES) {
            startDragItem(activity, dragType);

            HistogramWatcher histogramWatcher =
                    HistogramWatcher.newBuilder()
                            .expectIntRecord(
                                    String.format(
                                            "Android.DragDrop.%s.FromStrip.Result",
                                            dragType.mSelectionType),
                                    DragDropResult.IGNORED_TAB_SWITCHER)
                            .expectNoRecords("Android.DragDrop.Tab.Type")
                            .expectNoRecords("Android.DragDrop.TabGroup.Type")
                            .expectNoRecords("Android.DragDrop.MultiTab.Type")
                            .build();

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        ChromeTabbedOnDragListener listener = createOnDragListener(activity);
                        View contentView = activity.getCompositorViewHolderForTesting();

                        assertTrue(
                                "ACTION_DRAG_STARTED should succeed before drop",
                                listener.onDrag(
                                        contentView,
                                        createMockDragEvent(
                                                DragEvent.ACTION_DRAG_STARTED,
                                                /* x= */ 10f,
                                                /* y= */ 10f,
                                                dragType.mMimeType)));
                        assertFalse(
                                "ACTION_DROP should be rejected when Hub is visible",
                                listener.onDrag(
                                        contentView,
                                        createMockDragEvent(
                                                DragEvent.ACTION_DROP,
                                                /* x= */ 10f,
                                                /* y= */ 10f,
                                                dragType.mMimeType)));
                        assertFalse(
                                "DragDropGlobalState should not mark drop as handled",
                                DragDropGlobalState.didChromeHandleDrop());
                        assertEquals(
                                "Tab count should remain unchanged",
                                initialTabCount,
                                activity.getCurrentTabModel().getCount());
                    });

            histogramWatcher.assertExpected();
            clearSimulatedDragState();
        }
    }

    // ============================================================================================
    // Group 2: ACTION_DROP in Same Instance Rejected
    // ============================================================================================

    @Test
    @LargeTest
    public void testOnDrag_ActionDrop_SameInstance() {
        ChromeTabbedActivity sourceActivity = setupSourceWindow(/* additionalTabs= */ 1);
        int initialSourceCount =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> sourceActivity.getCurrentTabModel().getCount());

        for (DragType dragType : REJECTION_DRAG_TYPES) {
            startDragItem(sourceActivity, dragType);

            HistogramWatcher histogramWatcher =
                    HistogramWatcher.newBuilder()
                            .expectIntRecord(
                                    String.format(
                                            "Android.DragDrop.%s.FromStrip.Result",
                                            dragType.mSelectionType),
                                    DragDropResult.IGNORED_SAME_INSTANCE)
                            .expectNoRecords("Android.DragDrop.Tab.Type")
                            .expectNoRecords("Android.DragDrop.TabGroup.Type")
                            .expectNoRecords("Android.DragDrop.MultiTab.Type")
                            .build();

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        ChromeTabbedOnDragListener listener = createOnDragListener(sourceActivity);
                        View contentView = sourceActivity.getCompositorViewHolderForTesting();

                        assertTrue(
                                "ACTION_DRAG_STARTED should succeed before drop",
                                listener.onDrag(
                                        contentView,
                                        createMockDragEvent(
                                                DragEvent.ACTION_DRAG_STARTED,
                                                /* x= */ 10f,
                                                /* y= */ 10f,
                                                dragType.mMimeType)));
                        assertFalse(
                                "ACTION_DROP on same instance content view should return false",
                                listener.onDrag(
                                        contentView,
                                        createMockDragEvent(
                                                DragEvent.ACTION_DROP,
                                                /* x= */ 10f,
                                                /* y= */ 10f,
                                                dragType.mMimeType)));
                        assertFalse(
                                "DragDropGlobalState should not mark drop as handled",
                                DragDropGlobalState.didChromeHandleDrop());
                        assertEquals(
                                "Source tab count should remain unchanged",
                                initialSourceCount,
                                sourceActivity.getCurrentTabModel().getCount());
                    });

            histogramWatcher.assertExpected();
            clearSimulatedDragState();
        }
    }

    // ============================================================================================
    // Group 3: ACTION_DROP Success (Same Model Reparenting & UserAction Verification)
    // ============================================================================================

    @Test
    @LargeTest
    public void testOnDrag_ActionDrop_Success() {
        verifyActionDropSuccess(DragType.TAB);
    }

    @Test
    @LargeTest
    public void testOnDrag_ActionDrop_Success_RecordTabRemovedFromGroup() {
        verifyActionDropSuccess(DragType.TAB_IN_GROUP);
    }

    @Test
    @LargeTest
    public void testOnDrag_ActionDrop_Success_TabGroup() {
        verifyActionDropSuccess(DragType.TAB_GROUP);
    }

    @Test
    @LargeTest
    public void testOnDrag_ActionDrop_Success_MultiTab() {
        verifyActionDropSuccess(DragType.MULTI_TAB);
    }

    private void verifyActionDropSuccess(DragType dragType) {
        ChromeTabbedActivity sourceActivity = setupSourceWindow(/* additionalTabs= */ 2);
        ChromeTabbedActivity destActivity =
                setupDestinationWindow(sourceActivity, /* additionalTabs= */ 2);

        // Select tab at index 1 in destination window so indexOf(destTab) + 1 == 2.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabModel destModel = destActivity.getCurrentTabModel();
                    TabModelUtils.setIndex(destModel, 1);
                });
        int expectedStartIndex = 2;

        DragSession dragSession = startDragItem(sourceActivity, dragType);

        // FromStrip.Result == SUCCESS is recorded by the source strip's
        // TabDragHandlerBase#finishDrag upon ACTION_DRAG_ENDED.
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                String.format("Android.DragDrop.%s.Type", dragType.mSelectionType),
                                DragDropType.TAB_STRIP_TO_CONTENT)
                        .expectIntRecord(
                                String.format(
                                        "Android.DragDrop.%s.FromStrip.Result",
                                        dragType.mSelectionType),
                                DragDropResult.SUCCESS)
                        .build();

        UserActionTester userActionTester = new UserActionTester();
        try {
            dispatchContentDropAndVerifyReparenting(
                    sourceActivity, destActivity, dragType, dragSession, expectedStartIndex);

            histogramWatcher.assertExpected();
            assertEquals(
                    "Unexpected MobileToolbarReorderTab.TabRemovedFromGroup action count",
                    dragType == DragType.TAB_IN_GROUP ? 1 : 0,
                    userActionTester.getActionCount("MobileToolbarReorderTab.TabRemovedFromGroup"));

            if (dragType == DragType.TAB_IN_GROUP) {
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            TabModel sourceModel =
                                    sourceActivity
                                            .getTabModelSelector()
                                            .getModel(/* incognito= */ false);
                            assertEquals(
                                    "Remaining tab in source group should stay grouped",
                                    1,
                                    sourceModel.getTabsInGroup(dragSession.mSourceGroupId).size());
                        });
            }
        } finally {
            userActionTester.tearDown();
        }
    }

    // ============================================================================================
    // Group 4: ACTION_DRAG_ENDED Re-enables NTP Search Box (Fakebox)
    // ============================================================================================

    @Test
    @LargeTest
    @DisableFeatures(ChromeFeatureList.USE_WEB_UI_NTP_ANDROID)
    public void testOnDrag_ActionDragEnded_ReenableSearchBox() {
        ChromeTabbedActivity sourceActivity = setupSourceWindow(/* additionalTabs= */ 0);

        // Open a destination window directly on a native NTP (tab 0) and a second NTP (tab 1) via
        // Public Transit, then re-select tab 0 so ACTION_DRAG_STARTED captures ntpTab0 before
        // switching to ntpTab1 mid-drag.
        RegularNewTabPageStation destStation = mCurrentStation.openNewWindowFast();
        ChromeTabbedActivity destActivity = destStation.getActivity();
        mDestActivities.add(destActivity);
        mCurrentStation = destStation.openNewTabFast();
        ThreadUtils.runOnUiThreadBlocking(
                () -> TabModelUtils.setIndex(destActivity.getCurrentTabModel(), 0));

        startSimulatedDragForTab(sourceActivity, /* tabIndex= */ 0);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Tab ntpTab0 = destActivity.getCurrentTabModel().getTabAt(0);
                    Tab ntpTab1 = destActivity.getCurrentTabModel().getTabAt(1);
                    NewTabPage ntp0 = (NewTabPage) ntpTab0.getNativePage();
                    NewTabPage ntp1 = (NewTabPage) ntpTab1.getNativePage();
                    assertNotNull("First tab should have a NewTabPage NativePage", ntp0);
                    assertNotNull("Second tab should have a NewTabPage NativePage", ntp1);

                    View searchBox0 = ntp0.getLayout().findViewById(R.id.search_box_text);
                    View searchBox1 = ntp1.getLayout().findViewById(R.id.search_box_text);
                    assertTrue("NTP 0 fakebox should start enabled", searchBox0.isEnabled());
                    assertTrue("NTP 1 fakebox should start enabled", searchBox1.isEnabled());

                    ChromeTabbedOnDragListener listener = createOnDragListener(destActivity);
                    View contentView = destActivity.getCompositorViewHolderForTesting();
                    DragEvent dragStartEvent =
                            createMockDragEvent(
                                    DragEvent.ACTION_DRAG_STARTED,
                                    /* x= */ 10f,
                                    /* y= */ 10f,
                                    MimeTypeUtils.CHROME_MIMETYPE_TAB);

                    // 1. Dispatch ACTION_DRAG_STARTED to both NTP search boxes (disabling them)
                    // and to ChromeTabbedOnDragListener while ntpTab0 is selected.
                    searchBox0.dispatchDragEvent(dragStartEvent);
                    searchBox1.dispatchDragEvent(dragStartEvent);
                    assertFalse(
                            "NTP 0 fakebox should be disabled upon drag start",
                            searchBox0.isEnabled());
                    assertFalse(
                            "NTP 1 fakebox should be disabled upon drag start",
                            searchBox1.isEnabled());

                    assertTrue(
                            "ACTION_DRAG_STARTED should return true",
                            listener.onDrag(contentView, dragStartEvent));

                    // 2. Switch selected tab in destination window from ntpTab0 to ntpTab1 before
                    // drag ends.
                    TabModelUtils.setIndex(destActivity.getCurrentTabModel(), 1);

                    // 3. Dispatch ACTION_DRAG_ENDED to ChromeTabbedOnDragListener and verify both
                    // the initial tab (ntpTab0) and the newly selected tab (ntpTab1) have their
                    // fakebox re-enabled.
                    DragEvent dragEndEvent =
                            createMockDragEvent(
                                    DragEvent.ACTION_DRAG_ENDED,
                                    /* x= */ 10f,
                                    /* y= */ 10f,
                                    MimeTypeUtils.CHROME_MIMETYPE_TAB,
                                    /* result= */ false);
                    assertFalse(
                            "ACTION_DRAG_ENDED should return false",
                            listener.onDrag(contentView, dragEndEvent));

                    assertTrue(
                            "Initial NTP tab fakebox should be re-enabled on ACTION_DRAG_ENDED",
                            searchBox0.isEnabled());
                    assertTrue(
                            "Currently selected NTP tab fakebox should be re-enabled on"
                                    + " ACTION_DRAG_ENDED",
                            searchBox1.isEnabled());
                });
    }

    // ============================================================================================
    // Group 5: Cross-Model Drop Success (When Incognito Is Opened as Tab in Mixed Window)
    // ============================================================================================

    @Test
    @LargeTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testOnDrag_ActionDrop_DifferentModel_Success() {
        verifyDropToDifferentModelSuccess(DragType.TAB);
    }

    @Test
    @LargeTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testOnDrag_ActionDrop_DifferentModel_Success_TabGroup() {
        verifyDropToDifferentModelSuccess(DragType.TAB_GROUP);
    }

    private void verifyDropToDifferentModelSuccess(DragType dragType) {
        ChromeTabbedActivity sourceActivity = setupSourceWindow(/* additionalTabs= */ 2);
        ChromeTabbedActivity destActivity =
                setupDestinationWindow(sourceActivity, /* additionalTabs= */ 1);
        int expectedStartIndex =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                destActivity
                                        .getTabModelSelector()
                                        .getModel(/* incognito= */ false)
                                        .getCount());

        // Open an incognito tab in the destination window so destination's active model is
        // Incognito while source is Regular.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    destActivity
                            .getTabCreator(/* incognito= */ true)
                            .launchUrl("about:blank", TabLaunchType.FROM_CHROME_UI);
                    destActivity.getTabModelSelector().selectModel(/* incognito= */ true);
                    assertTrue(
                            "Destination current model should be incognito",
                            destActivity.getCurrentTabModel().isIncognitoBranded());
                });

        // When dropping into a window whose active model differs from the dragged item's model,
        // ChromeDragDropUtils#handleDropInDifferentModel returns the end of the source's matching
        // model in the destination window (destRegularModel.getCount()).
        DragSession dragSession = startDragItem(sourceActivity, dragType);

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                String.format("Android.DragDrop.%s.Type", dragType.mSelectionType),
                                DragDropType.TAB_STRIP_TO_CONTENT)
                        .expectIntRecord(
                                String.format(
                                        "Android.DragDrop.%s.FromStrip.Result",
                                        dragType.mSelectionType),
                                DragDropResult.SUCCESS)
                        .build();

        dispatchContentDropAndVerifyReparenting(
                sourceActivity, destActivity, dragType, dragSession, expectedStartIndex);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(
                            "Destination incognito model count should remain unchanged",
                            1,
                            destActivity
                                    .getTabModelSelector()
                                    .getModel(/* incognito= */ true)
                                    .getCount());
                    assertFalse(
                            "Destination active model should switch to regular after drop",
                            destActivity.getTabModelSelector().isIncognitoSelected());
                });

        histogramWatcher.assertExpected();
    }

    // ============================================================================================
    // Group 6: Cross-Model Drop Rejected (When Incognito Is Opened as Separate Window)
    // ============================================================================================

    @Test
    @LargeTest
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testOnDrag_ActionDrop_DifferentModel_Fail_IncognitoAsNewWindow() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        ChromeTabbedActivity sourceActivity = setupSourceWindow(/* additionalTabs= */ 1);

        IncognitoNewTabPageStation destStation = mCurrentStation.openNewIncognitoWindowFast();
        mCurrentStation = destStation;
        ChromeTabbedActivity destActivity = destStation.getActivity();
        mDestActivities.add(destActivity);

        int initialSourceRegularCount =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                sourceActivity
                                        .getTabModelSelector()
                                        .getModel(/* incognito= */ false)
                                        .getCount());
        int initialDestTotalCount =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            assertTrue(
                                    "Destination should be a real incognito window",
                                    destActivity.isIncognitoWindow());
                            return destActivity.getTabModelSelector().getTotalTabCount();
                        });

        for (DragType dragType : REJECTION_DRAG_TYPES) {
            startDragItem(sourceActivity, dragType);

            HistogramWatcher histogramWatcher =
                    HistogramWatcher.newBuilder()
                            .expectNoRecords(
                                    String.format(
                                            "Android.DragDrop.%s.FromStrip.Result",
                                            dragType.mSelectionType))
                            .expectNoRecords("Android.DragDrop.Tab.Type")
                            .expectNoRecords("Android.DragDrop.TabGroup.Type")
                            .expectNoRecords("Android.DragDrop.MultiTab.Type")
                            .build();

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        ChromeTabbedOnDragListener listener = createOnDragListener(destActivity);
                        View contentView = destActivity.getCompositorViewHolderForTesting();

                        assertTrue(
                                "ACTION_DRAG_STARTED should succeed before drop",
                                listener.onDrag(
                                        contentView,
                                        createMockDragEvent(
                                                DragEvent.ACTION_DRAG_STARTED,
                                                /* x= */ 10f,
                                                /* y= */ 10f,
                                                dragType.mMimeType)));
                        assertFalse(
                                "ACTION_DROP should return false when dropping regular item onto"
                                        + " incognito window with incognito-as-window enabled",
                                listener.onDrag(
                                        contentView,
                                        createMockDragEvent(
                                                DragEvent.ACTION_DROP,
                                                /* x= */ 10f,
                                                /* y= */ 10f,
                                                dragType.mMimeType)));
                        assertFalse(
                                "DragDropGlobalState should not mark drop as handled",
                                DragDropGlobalState.didChromeHandleDrop());
                        assertEquals(
                                "Source regular tab count should remain unchanged",
                                initialSourceRegularCount,
                                sourceActivity
                                        .getTabModelSelector()
                                        .getModel(/* incognito= */ false)
                                        .getCount());
                        assertEquals(
                                "Destination total tab count should remain unchanged",
                                initialDestTotalCount,
                                destActivity.getTabModelSelector().getTotalTabCount());
                    });

            histogramWatcher.assertExpected();
            clearSimulatedDragState();
        }
    }

    // ============================================================================================
    // Shared Helpers
    // ============================================================================================

    private ChromeTabbedOnDragListener createOnDragListener(ChromeTabbedActivity activity) {
        return new ChromeTabbedOnDragListener(
                activity.getMultiInstanceMangerForTesting(),
                activity.getTabModelSelector(),
                activity,
                activity::getLayoutManager);
    }

    private void clearSimulatedDragState() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (DragDropGlobalState.hasValue()) {
                        DragDropGlobalState.clearForTesting();
                    }
                    TabDragHandlerBase.setDragTokenForTesting(null);
                });
    }

    private TabGroupId createTwoTabGroup(ChromeTabbedActivity sourceActivity) {
        List<Tab> tabsToGroup =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            TabModel sourceModel =
                                    sourceActivity
                                            .getTabModelSelector()
                                            .getModel(/* incognito= */ false);
                            return Arrays.asList(sourceModel.getTabAt(0), sourceModel.getTabAt(1));
                        });
        TabUiTestHelper.createTabGroup(sourceActivity, /* isIncognito= */ false, tabsToGroup);
        TabGroupId groupId =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                sourceActivity
                                        .getTabModelSelector()
                                        .getModel(/* incognito= */ false)
                                        .getTabAt(0)
                                        .getTabGroupId());
        assertNotNull("Created tab group should have a group ID", groupId);
        return groupId;
    }

    private DragSession startDragItem(ChromeTabbedActivity sourceActivity, DragType dragType) {
        if (dragType == DragType.TAB_GROUP) {
            TabGroupId groupId = createTwoTabGroup(sourceActivity);
            return new DragSession(
                    startSimulatedDragForGroup(sourceActivity, /* tabIndexInGroup= */ 0), groupId);
        }
        if (dragType == DragType.MULTI_TAB) {
            return new DragSession(
                    startSimulatedDragForTabs(
                            sourceActivity, Arrays.asList(0, 1), /* primaryTabIndex= */ 0),
                    /* sourceGroupId= */ null);
        }
        if (dragType == DragType.TAB_IN_GROUP) {
            TabGroupId sourceGroupId = createTwoTabGroup(sourceActivity);
            return new DragSession(
                    Collections.singletonList(
                            startSimulatedDragForTab(sourceActivity, /* tabIndex= */ 0)),
                    sourceGroupId);
        }
        if (dragType == DragType.TAB) {
            return new DragSession(
                    Collections.singletonList(
                            startSimulatedDragForTab(sourceActivity, /* tabIndex= */ 0)),
                    /* sourceGroupId= */ null);
        }
        throw new AssertionError("Unhandled DragType");
    }

    private void dispatchContentDropAndVerifyReparenting(
            ChromeTabbedActivity sourceActivity,
            ChromeTabbedActivity destActivity,
            DragType dragType,
            DragSession dragSession,
            int expectedStartIndex) {
        List<Integer> draggedTabIds = dragSession.mDraggedTabIds;
        int numDragged = draggedTabIds.size();
        int[] initialCounts =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                new int[] {
                                    sourceActivity.getTabModelSelector().getTotalTabCount(),
                                    destActivity.getTabModelSelector().getTotalTabCount(),
                                    sourceActivity
                                            .getTabModelSelector()
                                            .getModel(/* incognito= */ false)
                                            .getCount(),
                                    destActivity
                                            .getTabModelSelector()
                                            .getModel(/* incognito= */ false)
                                            .getCount(),
                                });
        int initialSourceTotalCount = initialCounts[0];
        int initialDestTotalCount = initialCounts[1];
        int initialSourceModelCount = initialCounts[2];
        int initialDestModelCount = initialCounts[3];

        DropDispatchResult dropResult =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            ChromeTabbedOnDragListener listener =
                                    createOnDragListener(destActivity);
                            View contentView = destActivity.getCompositorViewHolderForTesting();

                            assertTrue(
                                    "ACTION_DRAG_STARTED should succeed",
                                    listener.onDrag(
                                            contentView,
                                            createMockDragEvent(
                                                    DragEvent.ACTION_DRAG_STARTED,
                                                    /* x= */ 10f,
                                                    /* y= */ 10f,
                                                    dragType.mMimeType)));
                            boolean dropHandled =
                                    listener.onDrag(
                                            contentView,
                                            createMockDragEvent(
                                                    DragEvent.ACTION_DROP,
                                                    /* x= */ 10f,
                                                    /* y= */ 10f,
                                                    dragType.mMimeType));
                            assertTrue(
                                    "ACTION_DROP on destination content view should succeed",
                                    dropHandled);
                            assertTrue(
                                    "DragDropGlobalState should mark drop as handled after"
                                            + " ACTION_DROP",
                                    DragDropGlobalState.didChromeHandleDrop());
                            return new DropDispatchResult(listener, dropHandled);
                        });

        // Wait for reparenting to complete in both windows (tab group reparenting finishes
        // asynchronously when TabPersistentStore#resumeSaveTabList invokes onNewIntent).
        MultiWindowTestHelper.waitForTabs(
                "sourceActivity",
                sourceActivity,
                /* expectedTotalTabCount= */ initialSourceTotalCount - numDragged,
                /* expectedActiveTabId= */ Tab.INVALID_TAB_ID);
        MultiWindowTestHelper.waitForTabs(
                "destActivity",
                destActivity,
                /* expectedTotalTabCount= */ initialDestTotalCount + numDragged,
                /* expectedActiveTabId= */ Tab.INVALID_TAB_ID);

        // End the drag session on the source tab strip and destination content listener.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    View contentView = destActivity.getCompositorViewHolderForTesting();
                    DragEvent dragEndEvent =
                            createMockDragEvent(
                                    DragEvent.ACTION_DRAG_ENDED,
                                    /* x= */ 10f,
                                    /* y= */ 10f,
                                    dragType.mMimeType,
                                    /* result= */ dropResult.mDropHandled);
                    dropResult.mListener.onDrag(contentView, dragEndEvent);
                    getTabStripDragHandler(sourceActivity)
                            .onDrag(
                                    sourceActivity.findViewById(R.id.control_container),
                                    dragEndEvent);
                    assertFalse(
                            "DragDropGlobalState should be cleared after ACTION_DRAG_ENDED",
                            DragDropGlobalState.hasValue());
                });

        TabGroupId expectedDestGroupId =
                dragType == DragType.TAB_GROUP ? dragSession.mSourceGroupId : null;
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabModel sourceModel =
                            sourceActivity.getTabModelSelector().getModel(/* incognito= */ false);
                    TabModel destModel =
                            destActivity.getTabModelSelector().getModel(/* incognito= */ false);

                    assertEquals(
                            "Source model count should decrease by number of dragged tabs",
                            initialSourceModelCount - numDragged,
                            sourceModel.getCount());
                    assertEquals(
                            "Destination model count should increase by number of dragged tabs",
                            initialDestModelCount + numDragged,
                            destModel.getCount());

                    for (int i = 0; i < numDragged; i++) {
                        int tabId = draggedTabIds.get(i);
                        assertNull(
                                "Dragged tab should no longer exist in source model",
                                sourceModel.getTabById(tabId));
                        Tab destTab = destModel.getTabById(tabId);
                        assertNotNull("Dragged tab should exist in destination model", destTab);
                        assertEquals(
                                "Dragged tab should land at expected index in destination model",
                                expectedStartIndex + i,
                                destModel.indexOf(destTab));
                        assertEquals(
                                "Unexpected tab group ID on reparented tab in destination model",
                                expectedDestGroupId,
                                destTab.getTabGroupId());
                    }

                    if (expectedDestGroupId != null) {
                        assertEquals(
                                "Destination tab group should preserve all grouped tabs",
                                numDragged,
                                destModel.getTabsInGroup(expectedDestGroupId).size());
                    }
                });
    }
}
