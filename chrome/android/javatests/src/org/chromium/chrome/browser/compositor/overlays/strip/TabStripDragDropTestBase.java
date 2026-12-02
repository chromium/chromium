// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;

import android.content.ClipDescription;
import android.os.Build;
import android.view.DragEvent;
import android.view.View;

import org.junit.After;
import org.junit.AfterClass;
import org.junit.BeforeClass;
import org.junit.Rule;

import org.chromium.base.ThreadUtils;
import org.chromium.base.Token;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.compositor.overlays.strip.reorder.TabStripDragHandler;
import org.chromium.chrome.browser.dragdrop.ChromeDropDataAndroid;
import org.chromium.chrome.browser.dragdrop.ChromeMultiTabDropDataAndroid;
import org.chromium.chrome.browser.dragdrop.ChromeTabDropDataAndroid;
import org.chromium.chrome.browser.dragdrop.ChromeTabGroupDropDataAndroid;
import org.chromium.chrome.browser.multiwindow.MultiWindowTestHelper;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadata;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadataExtractor;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tasks.tab_management.TabDragHandlerBase;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.Journeys;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.tab_strip.TabStripFacility;
import org.chromium.chrome.test.transit.tabmodel.TabsPinnedStatusCondition;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.dragdrop.DragDropGlobalState;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/** Base class for Tab Strip drag-and-drop integration tests. */
@Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
@MinAndroidSdkLevel(Build.VERSION_CODES.S)
@DoNotBatch(reason = "This test suite tests multi-window instances.")
public abstract class TabStripDragDropTestBase {
    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    protected CtaPageStation mCurrentStation;
    protected TabStripFacility<CtaPageStation> mTabStrip;
    protected StripLayoutHelper mStripLayoutHelper;
    protected final List<ChromeTabbedActivity> mDestActivities = new ArrayList<>();

    @BeforeClass
    public static void setUpBeforeClass() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
    }

    @AfterClass
    public static void tearDownAfterClass() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
    }

    @After
    public void tearDown() {
        for (ChromeTabbedActivity activity : mDestActivities) {
            ApplicationTestUtils.finishActivity(activity);
        }
        mDestActivities.clear();

        if (DragDropGlobalState.hasValue()) {
            DragDropGlobalState.clearForTesting();
        }
        TabDragHandlerBase.setDragTokenForTesting(null);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ChromeTabbedActivity activity = mActivityTestRule.getActivity();
                    if (activity != null && !activity.isActivityFinishingOrDestroyed()) {
                        TabStripDragHandler dragHandler = getTabStripDragHandler(activity);
                        if (dragHandler != null) {
                            dragHandler.setDragSourceViewForTesting(null);
                        }
                        if (mStripLayoutHelper != null
                                && mStripLayoutHelper.getInReorderModeForTesting()) {
                            mStripLayoutHelper.stopReorderMode(/* isDragCancelled= */ false);
                        }
                        activity.getCurrentTabModel()
                                .clearMultiSelection(/* notifyObservers= */ false);
                    }
                });
    }

    protected ChromeTabbedActivity setupSourceWindow(int additionalTabs) {
        mCurrentStation = mActivityTestRule.startOnBlankPage();
        ChromeTabbedActivity sourceActivity = mCurrentStation.getActivity();
        if (additionalTabs > 0) {
            mCurrentStation =
                    Journeys.createTabsFast(
                            mCurrentStation,
                            Collections.nCopies(additionalTabs, "about:blank"),
                            /* isIncognito= */ false,
                            WebPageStation::newBuilder);
        }
        mTabStrip = mCurrentStation.expectTabStrip();
        mStripLayoutHelper =
                mTabStrip.stripLayoutHelperManagerElement.value().getActiveStripLayoutHelper();
        return sourceActivity;
    }

    protected ChromeTabbedActivity setupDestinationWindow(
            ChromeTabbedActivity sourceActivity, int additionalTabs) {
        CtaPageStation destStation =
                mCurrentStation
                        .startActivityTo(
                                MultiWindowTestHelper.createNewWindowIntent(sourceActivity))
                        .reach(CtaPageStation.newGenericBuilder().inNewWindow());
        if (additionalTabs > 0) {
            destStation =
                    Journeys.createTabsFast(
                            destStation,
                            Collections.nCopies(additionalTabs, "about:blank"),
                            /* isIncognito= */ false,
                            WebPageStation::newBuilder);
        }
        mCurrentStation = destStation;
        ChromeTabbedActivity destActivity = destStation.getActivity();
        mDestActivities.add(destActivity);
        mTabStrip = destStation.expectTabStrip();
        return destActivity;
    }

    /** Pins the tabs at |indices| in the current window and waits for its strip to settle. */
    protected void pinTabs(int... indices) {
        TabModel model = mCurrentStation.getTabModel();
        List<Integer> tabIds = new ArrayList<>();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    for (int index : indices) {
                        tabIds.add(model.getTabAt(index).getId());
                    }
                });
        mCurrentStation
                .runOnUiThreadTo(
                        () -> {
                            for (int tabId : tabIds) {
                                model.pinTab(tabId, /* showUngroupDialog= */ false);
                            }
                        })
                .waitForAnd(
                        new TabsPinnedStatusCondition(model, tabIds, /* shouldBePinned= */ true))
                .reach(mTabStrip.settled());
    }

    protected void startSimulatedDrag(
            ChromeTabbedActivity sourceActivity, ChromeDropDataAndroid dropData) {
        int sourceInstanceId =
                sourceActivity.getMultiInstanceMangerForTesting().getCurrentInstanceId();
        Token token =
                DragDropGlobalState.store(
                        sourceInstanceId, dropData, /* dragShadowBuilder= */ null);
        TabDragHandlerBase.setDragTokenForTesting(token);
        getTabStripDragHandler(sourceActivity)
                .setDragSourceViewForTesting(sourceActivity.findViewById(R.id.control_container));
        assertTrue("DragDropGlobalState should have value", DragDropGlobalState.hasValue());
    }

    protected int startSimulatedDragForTab(ChromeTabbedActivity sourceActivity, int tabIndex) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabModel sourceModel = sourceActivity.getCurrentTabModel();
                    Tab tab = sourceModel.getTabAt(tabIndex);
                    startSimulatedDrag(
                            sourceActivity,
                            new ChromeTabDropDataAndroid.Builder()
                                    .withTab(tab)
                                    .withTabInGroup(sourceModel.isTabInTabGroup(tab))
                                    .build());
                    return tab.getId();
                });
    }

    protected List<Integer> startSimulatedDragForGroup(
            ChromeTabbedActivity sourceActivity, int tabIndexInGroup) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabModel sourceModel = sourceActivity.getCurrentTabModel();
                    Tab groupedTab = sourceModel.getTabAt(tabIndexInGroup);
                    TabGroupId groupId = groupedTab.getTabGroupId();
                    int sourceInstanceId =
                            sourceActivity
                                    .getMultiInstanceMangerForTesting()
                                    .getCurrentInstanceId();
                    List<Tab> groupTabs = sourceModel.getTabsInGroup(groupId);
                    TabGroupMetadata metadata =
                            TabGroupMetadataExtractor.extractTabGroupMetadata(
                                    sourceModel,
                                    groupTabs,
                                    sourceInstanceId,
                                    TabModelUtils.getCurrentTabId(sourceModel));
                    ChromeDropDataAndroid dropData =
                            new ChromeTabGroupDropDataAndroid.Builder()
                                    .withTabs(groupTabs)
                                    .withTabGroupMetadata(metadata)
                                    .build();
                    startSimulatedDrag(sourceActivity, dropData);

                    List<Integer> tabIds = new ArrayList<>();
                    for (Tab tab : groupTabs) {
                        tabIds.add(tab.getId());
                    }
                    return tabIds;
                });
    }

    protected List<Integer> startSimulatedDragForTabs(
            ChromeTabbedActivity sourceActivity,
            List<Integer> tabIndicesToDrag,
            int primaryTabIndex) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabModel sourceModel = sourceActivity.getCurrentTabModel();
                    List<Tab> tabsToDrag = new ArrayList<>();
                    List<Integer> draggedTabIds = new ArrayList<>();
                    // Multi-tab reparenting inserts each tab at the same start index, which
                    // reverses their final order in the destination window. Reverse the list
                    // so tabs land in their original sequence.
                    for (int i = tabIndicesToDrag.size() - 1; i >= 0; i--) {
                        tabsToDrag.add(sourceModel.getTabAt(tabIndicesToDrag.get(i)));
                    }
                    for (int index : tabIndicesToDrag) {
                        draggedTabIds.add(sourceModel.getTabAt(index).getId());
                    }
                    Tab primaryTab = sourceModel.getTabAt(primaryTabIndex);
                    ChromeDropDataAndroid dropData =
                            new ChromeMultiTabDropDataAndroid.Builder()
                                    .withTabs(tabsToDrag)
                                    .withPrimaryTab(primaryTab)
                                    .build();
                    startSimulatedDrag(sourceActivity, dropData);
                    return draggedTabIds;
                });
    }

    protected TabStripDragHandler getTabStripDragHandler(ChromeTabbedActivity activity) {
        StripLayoutHelperManager manager =
                activity.getLayoutManager() != null
                        ? activity.getLayoutManager().getStripLayoutHelperManager()
                        : null;
        return manager != null ? manager.getTabStripDragHandlerForTesting() : null;
    }

    protected float getDropXPxForIndex(ChromeTabbedActivity destActivity, int index) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    StripLayoutHelper destHelper =
                            TabStripTestUtils.getActiveStripLayoutHelper(destActivity);
                    StripLayoutTab[] destTabs = destHelper.getStripLayoutTabsForTesting();
                    float density = destActivity.getResources().getDisplayMetrics().density;
                    return destTabs[index].getTouchTargetLeft() * density;
                });
    }

    protected float getDropXPxForTabCenter(ChromeTabbedActivity destActivity, int index) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    StripLayoutHelper destHelper =
                            TabStripTestUtils.getActiveStripLayoutHelper(destActivity);
                    StripLayoutTab[] destTabs = destHelper.getStripLayoutTabsForTesting();
                    float density = destActivity.getResources().getDisplayMetrics().density;
                    return (destTabs[index].getDrawX() + destTabs[index].getWidth() / 2) * density;
                });
    }

    protected float getDropXPxBeyondEnd(ChromeTabbedActivity destActivity) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    StripLayoutHelper destHelper =
                            TabStripTestUtils.getActiveStripLayoutHelper(destActivity);
                    float density = destActivity.getResources().getDisplayMetrics().density;
                    return destHelper.getWidthForTesting() * density + 100f;
                });
    }

    protected void dispatchDragHover(
            ChromeTabbedActivity destActivity, float hoverXPx, String mimeType) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabStripDragHandler destDragHandler = getTabStripDragHandler(destActivity);
                    View destContainerView = destActivity.findViewById(R.id.control_container);

                    destDragHandler.onDrag(
                            destContainerView,
                            createMockDragEvent(
                                    DragEvent.ACTION_DRAG_STARTED,
                                    /* x= */ 0f,
                                    /* y= */ 0f,
                                    mimeType));
                    destDragHandler.onDrag(
                            destContainerView,
                            createMockDragEvent(
                                    DragEvent.ACTION_DRAG_ENTERED,
                                    hoverXPx,
                                    /* y= */ 0f,
                                    mimeType));
                    // TabStripDragHandler ignores ACTION_DRAG_ENTERED and consumes the first
                    // ACTION_DRAG_LOCATION to trigger #onDragEnter. A second ACTION_DRAG_LOCATION
                    // is required to trigger #onDragLocationInStrip / #updateReorderPosition.
                    destDragHandler.onDrag(
                            destContainerView,
                            createMockDragEvent(
                                    DragEvent.ACTION_DRAG_LOCATION,
                                    hoverXPx,
                                    /* y= */ 0f,
                                    mimeType));
                    destDragHandler.onDrag(
                            destContainerView,
                            createMockDragEvent(
                                    DragEvent.ACTION_DRAG_LOCATION,
                                    hoverXPx,
                                    /* y= */ 0f,
                                    mimeType));

                    TabStripTestUtils.getActiveStripLayoutHelper(destActivity).finishAnimations();
                });
    }

    protected void dispatchDropAndEnd(
            ChromeTabbedActivity sourceActivity,
            ChromeTabbedActivity destActivity,
            float dropXPx,
            String mimeType) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    getTabStripDragHandler(destActivity)
                            .onDrag(
                                    destActivity.findViewById(R.id.control_container),
                                    createMockDragEvent(
                                            DragEvent.ACTION_DROP, dropXPx, /* y= */ 0f, mimeType));
                });

        // Let the drop and reparenting complete before ending the drag session.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    DragEvent dragEndEvent =
                            createMockDragEvent(
                                    DragEvent.ACTION_DRAG_ENDED,
                                    /* x= */ 0f,
                                    /* y= */ 0f,
                                    mimeType,
                                    /* result= */ true);
                    getTabStripDragHandler(sourceActivity)
                            .onDrag(
                                    sourceActivity.findViewById(R.id.control_container),
                                    dragEndEvent);
                    getTabStripDragHandler(destActivity)
                            .onDrag(
                                    destActivity.findViewById(R.id.control_container),
                                    dragEndEvent);
                    TabStripTestUtils.getActiveStripLayoutHelper(destActivity).finishAnimations();
                });
    }

    protected DragEvent createMockDragEvent(int action, float x, float y, String mimeType) {
        return createMockDragEvent(action, x, y, mimeType, /* result= */ false);
    }

    protected DragEvent createMockDragEvent(
            int action, float x, float y, String mimeType, boolean result) {
        DragEvent event = mock(DragEvent.class);
        doReturn(action).when(event).getAction();
        doReturn(x).when(event).getX();
        doReturn(y).when(event).getY();
        doReturn(result).when(event).getResult();

        ClipDescription clipDescription = new ClipDescription("drag_tabs", new String[] {mimeType});
        doReturn(clipDescription).when(event).getClipDescription();
        return event;
    }
}
