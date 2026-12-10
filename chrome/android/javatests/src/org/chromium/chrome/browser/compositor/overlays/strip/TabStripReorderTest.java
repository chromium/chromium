// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;

import android.content.ClipData;
import android.content.ClipDescription;
import android.os.Build;
import android.view.DragEvent;
import android.view.MotionEvent;
import android.view.View;

import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.MathUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerImpl;
import org.chromium.chrome.browser.compositor.overlays.strip.reorder.TabStripDragHandler;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.Journeys;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.tab_strip.TabStripFacility;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.dragdrop.DragAndDropDelegateImpl;
import org.chromium.ui.dragdrop.DragAndDropDelegateImpl.DragStartInterceptorForTesting;
import org.chromium.ui.dragdrop.DragDropGlobalState;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/**
 * Integration tests for within-strip tab, tab group, and multi-tab reordering on the Tab Strip.
 *
 * <p>Exercises the real {@link StripLayoutHelper}, {@link
 * org.chromium.chrome.browser.compositor.overlays.strip.reorder.ReorderDelegate}, {@link
 * TabStripDragHandler}, and native {@link TabModel} mutations within a single batched window.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
@MinAndroidSdkLevel(Build.VERSION_CODES.S)
@DisableIf.Device(DeviceFormFactor.AUTOMOTIVE) // crbug.com/462592111
public class TabStripReorderTest {
    private static final float DRAG_STEP_DP = 15f;
    private static final float EDGE_INSET_DP = 10f;

    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    private CtaPageStation mCurrentStation;
    private TabStripFacility<CtaPageStation> mTabStrip;
    private ChromeTabbedActivity mActivity;
    private TabModel mTabModel;
    private StripLayoutHelper mStripLayoutHelper;
    private @Nullable ClipData mCapturedClipData;

    @BeforeClass
    public static void setUpBeforeClass() {
        // TabStripDragHandler is only constructed when multi-instance API 31 is enabled.
        // Registers its own class-scoped ResettersForTesting cleanup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
    }

    @Before
    public void setUp() {
        DragAndDropDelegateImpl.setDragStartInterceptorForTesting(
                new DragStartInterceptorForTesting() {
                    @Override
                    public boolean onDragStarting(View containerView, @Nullable ClipData clipData) {
                        mCapturedClipData = clipData;
                        return true;
                    }

                    @Override
                    public void onDragStarted(View containerView, @Nullable ClipData clipData) {}
                });
        // Start in LTR before any @Test runs so testReorder_SingleTab_Rtl keeps tab 0 and strip
        // buttons initialized in LTR even after lazy Activity launch (crbug.com/543896771).
        mCurrentStation = mActivityTestRule.startOnBlankPage();
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (mActivity == null || mActivity.isActivityFinishingOrDestroyed()) return;
                    TabStripDragHandler dragHandler = getTabStripDragHandler();
                    if (dragHandler != null && dragHandler.isViewDraggingInProgress()) {
                        // End through TabStripDragHandler first so mHoveringInStrip, back press,
                        // pending runnables, and TabDragStateData are released cleanly on failure.
                        dragHandler.handleEscPress();
                        dragHandler.onDrag(
                                mActivity.findViewById(R.id.control_container),
                                createMockDragEvent(
                                        DragEvent.ACTION_DRAG_ENDED,
                                        /* x= */ 0f,
                                        /* y= */ 0f,
                                        /* clipDescription= */ null,
                                        /* result= */ false));
                    }
                    if (mStripLayoutHelper != null) {
                        mStripLayoutHelper.onUpOrCancel(/* eventTimeMs= */ 0L);
                        mStripLayoutHelper.finishAnimations();
                    }
                    if (mTabModel != null) {
                        mTabModel.clearMultiSelection(/* notifyObservers= */ false);
                    }
                });
    }

    // ============================================================================================
    // Single-Tab In-Strip Reorder
    // ============================================================================================

    @Test
    @MediumTest
    public void testReorder_SingleTab_Rtl() {
        // Register before setRtlForTesting() so LIFO reset order refreshes margins after LTR is
        // restored.
        ResettersForTesting.register(
                () -> ThreadUtils.runOnUiThreadBlocking(this::refreshStripForLayoutDirection));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    LocalizationUtils.setRtlForTesting(true);
                    refreshStripForLayoutDirection();
                });

        List<Integer> tabIds = setupTabs(/* totalTabs= */ 3);
        // Drag tab 1 (created after RTL was enabled so its touch insets are RTL) past tab 2.
        dragTabToEdge(
                /* tabIndex= */ 1,
                /* toEnd= */ true,
                /* cancel= */ false,
                /* beforeRelease= */ null);

        assertTabOrder(tabIds.get(0), tabIds.get(2), tabIds.get(1));
    }

    @Test
    @MediumTest
    public void testReorder_SingleTab_MergeIntoExpandedGroup() {
        List<Integer> tabIds = setupTabs(/* totalTabs= */ 3);
        TabGroupId groupId = mTabStrip.createTabGroupFast(1, 2);

        // 0.4 * effectiveTabWidth crosses getDragInThreshold() (0.265) and, after the group title
        // shift, stays well below getTabSwapThreshold() (0.53) so the tab lands at group index 0.
        dragTabTowardEndByTabWidth(/* tabIndex= */ 0, /* fraction= */ 0.4f);

        assertTabOrder(tabIds.get(0), tabIds.get(1), tabIds.get(2));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(
                            "Dragged tab should merge into the expanded group",
                            groupId,
                            mTabModel.getTabById(tabIds.get(0)).getTabGroupId());
                    assertEquals(
                            "Expanded group should now contain 3 tabs",
                            3,
                            mTabModel.getTabCountForGroup(groupId));
                });
    }

    @Test
    @MediumTest
    public void testReorder_SingleTab_DragOutOfGroup() {
        List<Integer> tabIds = setupTabs(/* totalTabs= */ 3);
        TabGroupId groupId = mTabStrip.createTabGroupFast(0, 1);

        dragTabToEdge(
                /* tabIndex= */ 1,
                /* toEnd= */ true,
                /* cancel= */ false,
                /* beforeRelease= */ null);

        assertTabOrder(tabIds.get(0), tabIds.get(2), tabIds.get(1));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertNull(
                            "Dragged tab should be ungrouped after crossing group boundary",
                            mTabModel.getTabById(tabIds.get(1)).getTabGroupId());
                    assertEquals(
                            "Remaining tab should stay in the original group",
                            groupId,
                            mTabModel.getTabById(tabIds.get(0)).getTabGroupId());
                    assertEquals(
                            "Original group should now have 1 tab",
                            1,
                            mTabModel.getTabCountForGroup(groupId));
                });
    }

    @Test
    @MediumTest
    public void testReorder_SingleTab_SkipCollapsedGroup() {
        List<Integer> tabIds = setupTabs(/* totalTabs= */ 4);
        TabGroupId collapsedGroupId = mTabStrip.createTabGroupFast(1, 2);
        mTabStrip.collapseTabGroupFast(collapsedGroupId);

        dragTabToEdge(
                /* tabIndex= */ 0,
                /* toEnd= */ true,
                /* cancel= */ false,
                /* beforeRelease= */ null);

        assertTabOrder(tabIds.get(1), tabIds.get(2), tabIds.get(3), tabIds.get(0));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertNull(
                            "Dragged tab should remain ungrouped after skipping collapsed group",
                            mTabModel.getTabById(tabIds.get(0)).getTabGroupId());
                    assertTrue(
                            "Collapsed group should remain collapsed",
                            mTabModel.getTabGroupCollapsed(collapsedGroupId));
                    assertEquals(
                            "Collapsed group size should remain unchanged",
                            2,
                            mTabModel.getTabCountForGroup(collapsedGroupId));
                });
    }

    @Test
    @MediumTest
    public void testReorder_SingleTab_PinnedBoundaryClamping() {
        List<Integer> tabIds = setupTabs(/* totalTabs= */ 4);
        mTabStrip.pinTabsFast(0, 1);

        // 1. Drag pinned tab 0 right past pinned tab 1 and over the unpinned section.
        dragTabToEdge(
                /* tabIndex= */ 0,
                /* toEnd= */ true,
                /* cancel= */ false,
                /* beforeRelease= */ null);

        assertTabOrder(tabIds.get(1), tabIds.get(0), tabIds.get(2), tabIds.get(3));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(
                            "Pinned tab should remain pinned after reordering",
                            mTabModel.getTabById(tabIds.get(0)).getIsPinned());
                    assertTrue(
                            "Other pinned tab should remain pinned",
                            mTabModel.getTabById(tabIds.get(1)).getIsPinned());
                });

        // 2. Drag unpinned tab 3 left across unpinned tab 2 and over the pinned section.
        // Verifies both leftward reorder past tab 2 and staying at the pinned boundary (index 2).
        dragTabToEdge(
                /* tabIndex= */ 3,
                /* toEnd= */ false,
                /* cancel= */ false,
                /* beforeRelease= */ null);

        assertTabOrder(tabIds.get(1), tabIds.get(0), tabIds.get(3), tabIds.get(2));
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        assertFalse(
                                "Unpinned tab should remain unpinned and clamped after pinned tabs",
                                mTabModel.getTabById(tabIds.get(3)).getIsPinned()));
    }

    @Test
    @MediumTest
    public void testReorder_SingleTab_CancelRestoresOriginIndex() {
        List<Integer> tabIds = setupTabs(/* totalTabs= */ 3);

        dragTabToEdge(
                /* tabIndex= */ 0,
                /* toEnd= */ true,
                /* cancel= */ true,
                () -> assertTabOrderOnUiThread(tabIds.get(1), tabIds.get(2), tabIds.get(0)));

        assertTabOrder(tabIds.get(0), tabIds.get(1), tabIds.get(2));
    }

    // ============================================================================================
    // Tab Group In-Strip Reorder
    // ============================================================================================

    @Test
    @MediumTest
    public void testReorder_TabGroup_PastExpandedAndCollapsedGroups() {
        List<Integer> tabIds = setupTabs(/* totalTabs= */ 4);
        // Select tab 0 before collapsing the group on tab 3 so the active tab is not inside it.
        selectTab(tabIds.get(0));
        TabGroupId collapsedGroupId = mTabStrip.createTabGroupFast(3);
        mTabStrip.collapseTabGroupFast(collapsedGroupId);
        TabGroupId expandedGroupId = mTabStrip.createTabGroupFast(2);
        TabGroupId draggedGroupId = mTabStrip.createTabGroupFast(0, 1);

        dragGroupToEdge(
                draggedGroupId, /* toEnd= */ true, /* cancel= */ false, /* beforeRelease= */ null);

        assertTabOrder(tabIds.get(2), tabIds.get(3), tabIds.get(0), tabIds.get(1));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(
                            draggedGroupId, mTabModel.getTabById(tabIds.get(0)).getTabGroupId());
                    assertEquals(
                            draggedGroupId, mTabModel.getTabById(tabIds.get(1)).getTabGroupId());
                    assertEquals(
                            expandedGroupId, mTabModel.getTabById(tabIds.get(2)).getTabGroupId());
                    assertEquals(
                            collapsedGroupId, mTabModel.getTabById(tabIds.get(3)).getTabGroupId());
                    assertTrue(
                            "Collapsed group should remain collapsed",
                            mTabModel.getTabGroupCollapsed(collapsedGroupId));
                });
    }

    @Test
    @MediumTest
    public void testReorder_TabGroup_BlockedByPinnedTabs() {
        // Place an ungrouped tab at index 1 so dragging left verifies movement past index 1 before
        // stopping after pinned tab 0.
        List<Integer> tabIds = setupTabs(/* totalTabs= */ 4);
        mTabStrip.pinTabsFast(0);
        TabGroupId groupId = mTabStrip.createTabGroupFast(2, 3);

        dragGroupToEdge(
                groupId, /* toEnd= */ false, /* cancel= */ false, /* beforeRelease= */ null);

        assertTabOrder(tabIds.get(0), tabIds.get(2), tabIds.get(3), tabIds.get(1));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(mTabModel.getTabById(tabIds.get(0)).getIsPinned());
                    assertEquals(groupId, mTabModel.getTabById(tabIds.get(2)).getTabGroupId());
                    assertEquals(groupId, mTabModel.getTabById(tabIds.get(3)).getTabGroupId());
                });
    }

    @Test
    @MediumTest
    public void testReorder_TabGroup_CancelRestoresOriginIndex() {
        List<Integer> tabIds = setupTabs(/* totalTabs= */ 4);
        TabGroupId groupId = mTabStrip.createTabGroupFast(0, 1);

        dragGroupToEdge(
                groupId,
                /* toEnd= */ true,
                /* cancel= */ true,
                () ->
                        assertTabOrderOnUiThread(
                                tabIds.get(2), tabIds.get(3), tabIds.get(0), tabIds.get(1)));

        assertTabOrder(tabIds.get(0), tabIds.get(1), tabIds.get(2), tabIds.get(3));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(groupId, mTabModel.getTabById(tabIds.get(0)).getTabGroupId());
                    assertEquals(groupId, mTabModel.getTabById(tabIds.get(1)).getTabGroupId());
                });
    }

    // ============================================================================================
    // Multi-Tab In-Strip Reorder
    // ============================================================================================

    @Test
    @MediumTest
    public void testReorder_MultiTab_GatherAndMoveNonContiguousSelection() {
        List<Integer> tabIds = setupTabs(/* totalTabs= */ 4);
        multiSelectTabs(/* primaryTabId= */ tabIds.get(0), tabIds.get(2));

        dragTabToEdge(
                /* tabIndex= */ 0,
                /* toEnd= */ true,
                /* cancel= */ false,
                /* beforeRelease= */ null);

        assertTabOrder(tabIds.get(1), tabIds.get(3), tabIds.get(0), tabIds.get(2));
    }

    @Test
    @MediumTest
    public void testReorder_MultiTab_RetainFullGroupAndSkipCollapsedGroup() {
        List<Integer> tabIds = setupTabs(/* totalTabs= */ 5);
        TabGroupId collapsedGroupId = mTabStrip.createTabGroupFast(3);
        mTabStrip.collapseTabGroupFast(collapsedGroupId);
        TabGroupId retainedGroupId = mTabStrip.createTabGroupFast(0, 1);
        multiSelectTabs(/* primaryTabId= */ tabIds.get(2), tabIds.get(0), tabIds.get(1));

        dragTabToEdge(
                /* tabIndex= */ 2,
                /* toEnd= */ true,
                /* cancel= */ false,
                /* beforeRelease= */ null);

        assertTabOrder(tabIds.get(3), tabIds.get(4), tabIds.get(0), tabIds.get(1), tabIds.get(2));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(
                            "Fully selected group should remain grouped",
                            retainedGroupId,
                            mTabModel.getTabById(tabIds.get(0)).getTabGroupId());
                    assertEquals(
                            "Fully selected group should remain grouped",
                            retainedGroupId,
                            mTabModel.getTabById(tabIds.get(1)).getTabGroupId());
                    assertNull(
                            "Ungrouped tab in selection should remain ungrouped",
                            mTabModel.getTabById(tabIds.get(2)).getTabGroupId());
                    assertTrue(
                            "Collapsed group should remain collapsed",
                            mTabModel.getTabGroupCollapsed(collapsedGroupId));
                });
    }

    @Test
    @MediumTest
    public void testReorder_MultiTab_MergeBlockIntoExpandedGroup() {
        List<Integer> tabIds = setupTabs(/* totalTabs= */ 4);
        TabGroupId groupId = mTabStrip.createTabGroupFast(2, 3);
        multiSelectTabs(/* primaryTabId= */ tabIds.get(1), tabIds.get(0));

        // 0.4 * effectiveTabWidth merges the block at group index 0 without swapping past tab 2.
        dragTabTowardEndByTabWidth(/* tabIndex= */ 1, /* fraction= */ 0.4f);

        assertTabOrder(tabIds.get(0), tabIds.get(1), tabIds.get(2), tabIds.get(3));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(
                            "First selected tab should merge into expanded group",
                            groupId,
                            mTabModel.getTabById(tabIds.get(0)).getTabGroupId());
                    assertEquals(
                            "Second selected tab should merge into expanded group",
                            groupId,
                            mTabModel.getTabById(tabIds.get(1)).getTabGroupId());
                    assertEquals(
                            "Expanded group should now contain 4 tabs",
                            4,
                            mTabModel.getTabCountForGroup(groupId));
                });
    }

    @Test
    @MediumTest
    public void testReorder_MultiTab_MixedPinnedAndUnpinned_CrossesBoundaryPreservingPartitions() {
        List<Integer> tabIds = setupTabs(/* totalTabs= */ 4);
        mTabStrip.pinTabsFast(0, 1);
        // Tab 1 already sits at the pinned boundary, so dragging primary unpinned tab 3 toward the
        // start moves tab 3 past tab 2 and crosses into the pinned partition to move tab 1 past
        // tab 0 without relying on initial gatherBlock() movement.
        multiSelectTabs(/* primaryTabId= */ tabIds.get(3), tabIds.get(1));

        dragTabToEdge(
                /* tabIndex= */ 3,
                /* toEnd= */ false,
                /* cancel= */ false,
                /* beforeRelease= */ null);

        assertTabOrder(tabIds.get(1), tabIds.get(0), tabIds.get(3), tabIds.get(2));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(
                            "Selected pinned tab should remain pinned after reordering",
                            mTabModel.getTabById(tabIds.get(1)).getIsPinned());
                    assertTrue(
                            "Unselected pinned tab should remain pinned",
                            mTabModel.getTabById(tabIds.get(0)).getIsPinned());
                    assertFalse(
                            "Selected unpinned tab should remain unpinned",
                            mTabModel.getTabById(tabIds.get(3)).getIsPinned());
                    assertFalse(
                            "Unselected unpinned tab should remain unpinned",
                            mTabModel.getTabById(tabIds.get(2)).getIsPinned());
                });
    }

    // ============================================================================================
    // Setup & Drag Helpers
    // ============================================================================================

    private List<Integer> setupTabs(int totalTabs) {
        if (totalTabs > 1) {
            mCurrentStation =
                    Journeys.createTabsFast(
                            mCurrentStation,
                            Collections.nCopies(totalTabs - 1, "about:blank"),
                            /* isIncognito= */ false,
                            WebPageStation::newBuilder);
        }
        mTabStrip = mCurrentStation.expectTabStrip();
        mActivity = mCurrentStation.getActivity();
        mTabModel = mCurrentStation.getTabModel();
        mStripLayoutHelper = mTabStrip.getStripLayoutHelper();
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    List<Integer> tabIds = new ArrayList<>();
                    for (int i = 0; i < mTabModel.getCount(); i++) {
                        tabIds.add(mTabModel.getTabAt(i).getId());
                    }
                    return tabIds;
                });
    }

    private void selectTab(int tabId) {
        mCurrentStation = mTabStrip.expectTab(tabId).select(WebPageStation.newBuilder());
        mTabStrip = mCurrentStation.expectTabStrip();
        mStripLayoutHelper = mTabStrip.getStripLayoutHelper();
    }

    /** Activates the primary tab first: a non-empty multi-selection must contain the active tab. */
    private void multiSelectTabs(int primaryTabId, int... otherTabIds) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabModelUtils.setIndex(
                            mTabModel, TabModelUtils.getTabIndexById(mTabModel, primaryTabId));
                    Set<Integer> ids = new HashSet<>();
                    ids.add(primaryTabId);
                    for (int id : otherTabIds) {
                        ids.add(id);
                    }
                    mTabModel.setTabsMultiSelected(ids, /* isSelected= */ true);
                });
    }

    private void refreshStripForLayoutDirection() {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        if (activity == null || activity.isActivityFinishingOrDestroyed()) return;
        StripLayoutHelperManager manager =
                activity.getLayoutManager() != null
                        ? activity.getLayoutManager().getStripLayoutHelperManager()
                        : null;
        if (manager == null) return;
        manager.updateHelperEndMargins();
        StripLayoutHelper helper = manager.getActiveStripLayoutHelper();
        helper.finishAnimations();
        helper.updateLayout(LayoutManagerImpl.time());
    }

    private void syncStripLayout() {
        mStripLayoutHelper.finishAnimations();
        mStripLayoutHelper.updateLayout(LayoutManagerImpl.time());
    }

    private float getStripEdgeXDp(boolean toEnd) {
        boolean towardRight = toEnd ^ LocalizationUtils.isLayoutRtl();
        return towardRight
                ? mStripLayoutHelper.getWidthForTesting() - EDGE_INSET_DP
                : EDGE_INSET_DP;
    }

    private float getDragStartXDp(StripLayoutTab tab) {
        float touchWidth = tab.getTouchTargetRight() - tab.getTouchTargetLeft();
        // Target the leading quarter of the tab to avoid the trailing close button.
        return tab.getTouchTargetLeft()
                + touchWidth * (LocalizationUtils.isLayoutRtl() ? 0.75f : 0.25f);
    }

    private float getDragStartYDp(StripLayoutView view) {
        float stripHeightDp = mTabStrip.getStripLayoutHelperManager().getHeight();
        return Math.min(view.getDrawY() + view.getHeight() / 2f, stripHeightDp - 1f);
    }

    private void dragTabToEdge(
            int tabIndex, boolean toEnd, boolean cancel, @Nullable Runnable beforeRelease) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    syncStripLayout();
                    StripLayoutTab tab =
                            mStripLayoutHelper.getStripLayoutTabsForTesting()[tabIndex];
                    float startXDp = getDragStartXDp(tab);
                    float startYDp = getDragStartYDp(tab);
                    dragViewWithinStrip(
                            tab, startXDp, startYDp, getStripEdgeXDp(toEnd), cancel, beforeRelease);
                });
    }

    private void dragTabTowardEndByTabWidth(int tabIndex, float fraction) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    syncStripLayout();
                    StripLayoutTab tab =
                            mStripLayoutHelper.getStripLayoutTabsForTesting()[tabIndex];
                    float startXDp = getDragStartXDp(tab);
                    float startYDp = getDragStartYDp(tab);
                    float deltaDp =
                            fraction * (tab.getWidth() - StripLayoutUtils.TAB_OVERLAP_WIDTH_DP);
                    float targetXDp =
                            startXDp
                                    + MathUtils.flipSignIf(
                                            deltaDp, LocalizationUtils.isLayoutRtl());
                    dragViewWithinStrip(
                            tab,
                            startXDp,
                            startYDp,
                            targetXDp,
                            /* cancel= */ false,
                            /* beforeRelease= */ null);
                });
    }

    private void dragGroupToEdge(
            TabGroupId groupId, boolean toEnd, boolean cancel, @Nullable Runnable beforeRelease) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    syncStripLayout();
                    StripLayoutGroupTitle groupTitle =
                            mStripLayoutHelper.findGroupTitle(groupId.getToken());
                    assertNotNull("Group title should exist on strip", groupTitle);
                    float startXDp = groupTitle.getDrawX() + groupTitle.getWidth() / 2f;
                    float startYDp = getDragStartYDp(groupTitle);
                    dragViewWithinStrip(
                            groupTitle,
                            startXDp,
                            startYDp,
                            getStripEdgeXDp(toEnd),
                            cancel,
                            beforeRelease);
                });
    }

    /**
     * Drives a complete in-strip drag from {@code startXDp} to {@code targetXDp} on the UI thread.
     *
     * <p>Uses {@link StripLayoutHelper#onDown} + {@link StripLayoutHelper#drag} to enter reorder
     * mode through the real production entry point (when multi-instance API 31 is enabled),
     * intercepts OS drag startup via {@link DragStartInterceptorForTesting}, and dispatches stepped
     * {@link DragEvent}s through {@link TabStripDragHandler#onDrag}.
     */
    private void dragViewWithinStrip(
            StripLayoutView expectedView,
            float startXDp,
            float startYDp,
            float targetXDp,
            boolean cancel,
            @Nullable Runnable beforeRelease) {
        mCapturedClipData = null;
        assertEquals(
                "Drag start point should hit the intended strip view",
                expectedView,
                mStripLayoutHelper.getClickedViewForTesting(startXDp, startYDp));
        mStripLayoutHelper.onDown(startXDp, startYDp, MotionEvent.BUTTON_PRIMARY);
        mStripLayoutHelper.drag(startXDp, startYDp, /* deltaX= */ 0f);

        TabStripDragHandler dragHandler = getTabStripDragHandler();
        assertNotNull(
                "TabStripDragHandler should exist when multi-instance API 31 is enabled",
                dragHandler);
        assertTrue(
                "Intercepted drag-and-drop session should start",
                dragHandler.isViewDraggingInProgress());
        // Mirror Android cancelling the originating touch stream once drag-and-drop begins so
        // pressed-gesture state clears while reorder mode stays active.
        mStripLayoutHelper.onUpOrCancel(/* eventTimeMs= */ 0L);
        assertTrue(
                "Strip should remain in reorder mode after drag handoff",
                mStripLayoutHelper.getInReorderModeForTesting());

        View controlContainer = mActivity.findViewById(R.id.control_container);
        float density = mActivity.getResources().getDisplayMetrics().density;
        float startYPx = startYDp * density;
        assertNotNull("DragStartInterceptor should capture ClipData", mCapturedClipData);
        ClipDescription clipDescription = mCapturedClipData.getDescription();

        assertTrue(
                "ACTION_DRAG_STARTED should be accepted by TabStripDragHandler",
                dragHandler.onDrag(
                        controlContainer,
                        createMockDragEvent(
                                DragEvent.ACTION_DRAG_STARTED,
                                startXDp * density,
                                startYPx,
                                clipDescription,
                                /* result= */ false)));
        // First ACTION_DRAG_LOCATION enters the source strip, starts the wrapped reorder
        // strategy, and cancels the 50ms delayed exit runnable.
        assertTrue(
                "Initial ACTION_DRAG_LOCATION should enter source strip",
                dragHandler.onDrag(
                        controlContainer,
                        createMockDragEvent(
                                DragEvent.ACTION_DRAG_LOCATION,
                                startXDp * density,
                                startYPx,
                                clipDescription,
                                /* result= */ false)));
        mStripLayoutHelper.finishAnimations();

        float currXDp = startXDp;
        float direction = Math.signum(targetXDp - startXDp);
        while (direction != 0f && Math.abs(targetXDp - currXDp) > 0.5f) {
            float step = Math.min(DRAG_STEP_DP, Math.abs(targetXDp - currXDp));
            currXDp += direction * step;
            assertTrue(
                    "ACTION_DRAG_LOCATION should be handled on source strip at x=" + currXDp,
                    dragHandler.onDrag(
                            controlContainer,
                            createMockDragEvent(
                                    DragEvent.ACTION_DRAG_LOCATION,
                                    currXDp * density,
                                    startYPx,
                                    clipDescription,
                                    /* result= */ false)));
            mStripLayoutHelper.finishAnimations();
        }

        if (beforeRelease != null) {
            beforeRelease.run();
        }

        if (cancel) {
            assertTrue("handleEscPress should succeed during drag", dragHandler.handleEscPress());
            assertTrue(
                    "ACTION_DRAG_ENDED should be handled on source strip after cancel",
                    dragHandler.onDrag(
                            controlContainer,
                            createMockDragEvent(
                                    DragEvent.ACTION_DRAG_ENDED,
                                    currXDp * density,
                                    startYPx,
                                    clipDescription,
                                    /* result= */ false)));
        } else {
            assertTrue(
                    "ACTION_DROP should be handled on source strip",
                    dragHandler.onDrag(
                            controlContainer,
                            createMockDragEvent(
                                    DragEvent.ACTION_DROP,
                                    targetXDp * density,
                                    startYPx,
                                    clipDescription,
                                    /* result= */ false)));
            assertTrue(
                    "ACTION_DRAG_ENDED should be handled on source strip after drop",
                    dragHandler.onDrag(
                            controlContainer,
                            createMockDragEvent(
                                    DragEvent.ACTION_DRAG_ENDED,
                                    targetXDp * density,
                                    startYPx,
                                    clipDescription,
                                    /* result= */ true)));
        }

        syncStripLayout();
        assertFalse(
                "Strip should exit reorder mode after drag ends",
                mStripLayoutHelper.getInReorderModeForTesting());
        assertFalse(
                "DragDropGlobalState should be cleared after drag ends",
                DragDropGlobalState.hasValue());
    }

    private void assertTabOrder(int... expectedTabIds) {
        ThreadUtils.runOnUiThreadBlocking(() -> assertTabOrderOnUiThread(expectedTabIds));
    }

    private void assertTabOrderOnUiThread(int... expectedTabIds) {
        assertEquals("TabModel tab count mismatch", expectedTabIds.length, mTabModel.getCount());
        StripLayoutTab[] stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertEquals(
                "StripLayoutHelper tab count mismatch", expectedTabIds.length, stripTabs.length);
        for (int i = 0; i < expectedTabIds.length; i++) {
            assertEquals(
                    "TabModel mismatch at index " + i,
                    expectedTabIds[i],
                    mTabModel.getTabAt(i).getId());
            assertEquals(
                    "StripLayoutHelper mismatch at index " + i,
                    expectedTabIds[i],
                    stripTabs[i].getTabId());
        }
    }

    private @Nullable TabStripDragHandler getTabStripDragHandler() {
        if (mActivity == null || mActivity.getLayoutManager() == null) return null;
        StripLayoutHelperManager manager =
                mActivity.getLayoutManager().getStripLayoutHelperManager();
        return manager != null ? manager.getTabStripDragHandlerForTesting() : null;
    }

    private static DragEvent createMockDragEvent(
            int action,
            float x,
            float y,
            @Nullable ClipDescription clipDescription,
            boolean result) {
        DragEvent event = mock(DragEvent.class);
        doReturn(action).when(event).getAction();
        doReturn(x).when(event).getX();
        doReturn(y).when(event).getY();
        doReturn(result).when(event).getResult();
        doReturn(clipDescription).when(event).getClipDescription();
        return event;
    }
}
