// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.dragdrop;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.widget.TextView;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowToast;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestrator;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadata;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.ui.dragdrop.DragDropMetricUtils.DragDropResult;
import org.chromium.ui.dragdrop.DragDropMetricUtils.DragDropType;
import org.chromium.ui.dragdrop.DragDropMetricUtils.UrlIntentSource;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

/** Unit tests for {@link ChromeDragDropUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ChromeDragDropUtilsUnitTest {
    private static final int DEST_WINDOW_ID = 2;

    private Context mContext;
    private TabModelSelector mSelector;
    private TabModel mCurrentModel;
    private MultiInstanceOrchestrator mOrchestrator;

    @Before
    public void setUp() {
        mContext = Robolectric.buildActivity(Activity.class).setup().get();
        mSelector = mock(TabModelSelector.class);
        mCurrentModel = mock(TabModel.class);
        mOrchestrator = mock(MultiInstanceOrchestrator.class);
        when(mSelector.getCurrentModel()).thenReturn(mCurrentModel);
        MultiInstanceOrchestratorFactory.setInstanceForTesting(mOrchestrator);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(false);
    }

    @Test
    public void testGetDragDropTypeFromIntent() {
        testGetDragDropTypeFromIntent(UrlIntentSource.LINK, DragDropType.LINK_TO_NEW_INSTANCE);
        testGetDragDropTypeFromIntent(
                UrlIntentSource.TAB_IN_STRIP, DragDropType.TAB_STRIP_TO_NEW_INSTANCE);
        testGetDragDropTypeFromIntent(
                UrlIntentSource.UNKNOWN, DragDropType.UNKNOWN_TO_NEW_INSTANCE);
    }

    @Test
    public void testGetFromGlobalState_NullState_ReturnsNull() {
        assertNull(ChromeDragDropUtils.getTabFromGlobalState(null));
        assertNull(ChromeDragDropUtils.getTabsFromGlobalState(null));
        assertNull(ChromeDragDropUtils.getPrimaryTabFromGlobalState(null));
        assertNull(ChromeDragDropUtils.getTabGroupMetadataFromGlobalState(null));
    }

    @Test
    public void testDoesBelongToCurrentModel() {
        assertFalse(ChromeDragDropUtils.doesBelongToCurrentModel(false, null));
        assertFalse(ChromeDragDropUtils.doesBelongToCurrentModel(true, null));

        when(mSelector.getCurrentModel()).thenReturn(null);
        assertFalse(ChromeDragDropUtils.doesBelongToCurrentModel(false, mSelector));
        assertFalse(ChromeDragDropUtils.doesBelongToCurrentModel(true, mSelector));

        when(mSelector.getCurrentModel()).thenReturn(mCurrentModel);
        when(mCurrentModel.isIncognitoBranded()).thenReturn(false);
        assertTrue(ChromeDragDropUtils.doesBelongToCurrentModel(false, mSelector));
        assertFalse(ChromeDragDropUtils.doesBelongToCurrentModel(true, mSelector));

        when(mCurrentModel.isIncognitoBranded()).thenReturn(true);
        assertTrue(ChromeDragDropUtils.doesBelongToCurrentModel(true, mSelector));
        assertFalse(ChromeDragDropUtils.doesBelongToCurrentModel(false, mSelector));
    }

    @Test
    public void testHandleTabDropInWindow_sameModelInvokesCallbackAndRecordsMetrics() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.DragDrop.Tab.Type", DragDropType.TAB_STRIP_TO_TAB_STRIP);
        UserActionTester userActionTester = new UserActionTester();
        try {
            Tab tab = mock(Tab.class);
            AtomicInteger callbackIndex = new AtomicInteger(-1);

            assertTrue(
                    ChromeDragDropUtils.handleTabDropInWindow(
                            mContext,
                            tab,
                            /* isTabInGroup= */ true,
                            mSelector,
                            DEST_WINDOW_ID,
                            DragDropType.TAB_STRIP_TO_TAB_STRIP,
                            () -> 3,
                            callbackIndex::set));
            verify(mOrchestrator)
                    .moveTabsToWindowByIdChecked(
                            DEST_WINDOW_ID,
                            Collections.singletonList(tab),
                            3,
                            Tab.INVALID_TAB_ID,
                            true);
            assertEquals(3, callbackIndex.get());
            assertEquals(
                    1,
                    userActionTester.getActionCount("MobileToolbarReorderTab.TabRemovedFromGroup"));
            assertNull(ShadowToast.getLatestToast());
            histogramWatcher.assertExpected();
        } finally {
            userActionTester.tearDown();
        }
    }

    @Test
    public void testHandleTabDropInWindow_rejectedGroupedTabDoesNotRecordUserAction() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        UserActionTester userActionTester = new UserActionTester();
        try {
            Tab tab = mock(Tab.class);
            when(tab.isIncognitoBranded()).thenReturn(false);
            when(mCurrentModel.isIncognitoBranded()).thenReturn(true);

            assertFalse(
                    ChromeDragDropUtils.handleTabDropInWindow(
                            mContext,
                            tab,
                            /* isTabInGroup= */ true,
                            mSelector,
                            DEST_WINDOW_ID,
                            DragDropType.TAB_STRIP_TO_TAB_STRIP,
                            () -> 0,
                            /* onSameModelDrop= */ null));
            assertEquals(
                    0,
                    userActionTester.getActionCount("MobileToolbarReorderTab.TabRemovedFromGroup"));
            verifyNoInteractions(mOrchestrator);
        } finally {
            userActionTester.tearDown();
        }
    }

    @Test
    public void testHandleTabDropInWindow_crossModelNonIncognitoOtrTabUsesOtrModelAndShowsToast() {
        Tab tab = mock(Tab.class);
        TabModel otrModel = mock(TabModel.class);
        when(tab.isIncognitoBranded()).thenReturn(false);
        when(tab.isOffTheRecord()).thenReturn(true);
        when(mCurrentModel.isIncognitoBranded()).thenReturn(true);
        when(mSelector.getModel(true)).thenReturn(otrModel);
        when(otrModel.getCount()).thenReturn(4);
        AtomicBoolean supplierCalled = new AtomicBoolean(false);
        AtomicBoolean callbackCalled = new AtomicBoolean(false);

        assertTrue(
                ChromeDragDropUtils.handleTabDropInWindow(
                        mContext,
                        tab,
                        /* isTabInGroup= */ false,
                        mSelector,
                        DEST_WINDOW_ID,
                        DragDropType.TAB_STRIP_TO_CONTENT,
                        () -> {
                            supplierCalled.set(true);
                            return 0;
                        },
                        index -> callbackCalled.set(true)));
        verify(mOrchestrator)
                .moveTabsToWindowByIdChecked(
                        DEST_WINDOW_ID,
                        Collections.singletonList(tab),
                        4,
                        Tab.INVALID_TAB_ID,
                        true);
        assertFalse(supplierCalled.get());
        assertFalse(callbackCalled.get());
        assertLatestToastEquals(mContext.getString(R.string.tab_dropped_different_model));
    }

    @Test
    public void testHandleMultiTabDropInWindow_emptyListReturnsFalse() {
        assertFalse(
                ChromeDragDropUtils.handleMultiTabDropInWindow(
                        mContext,
                        Collections.emptyList(),
                        mSelector,
                        DEST_WINDOW_ID,
                        DragDropType.TAB_STRIP_TO_CONTENT,
                        () -> 0,
                        /* onSameModelDrop= */ null));
        verifyNoInteractions(mOrchestrator);
    }

    @Test
    public void testHandleMultiTabDropInWindow_sameModelInvokesCallbackAndRecordsMetrics() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.DragDrop.MultiTab.Type", DragDropType.TAB_STRIP_TO_TAB_STRIP);
        List<Tab> tabs = Arrays.asList(mock(Tab.class), mock(Tab.class));
        AtomicInteger callbackIndex = new AtomicInteger(-1);

        assertTrue(
                ChromeDragDropUtils.handleMultiTabDropInWindow(
                        mContext,
                        tabs,
                        mSelector,
                        DEST_WINDOW_ID,
                        DragDropType.TAB_STRIP_TO_TAB_STRIP,
                        () -> 2,
                        callbackIndex::set));
        verify(mOrchestrator)
                .moveTabsToWindowByIdChecked(DEST_WINDOW_ID, tabs, 2, Tab.INVALID_TAB_ID, true);
        assertEquals(2, callbackIndex.get());
        assertNull(ShadowToast.getLatestToast());
        histogramWatcher.assertExpected();
    }

    @Test
    public void testHandleMultiTabDropInWindow_crossModelAppendsAndShowsToast() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.DragDrop.MultiTab.Type", DragDropType.TAB_STRIP_TO_CONTENT);
        Tab tab1 = mock(Tab.class);
        Tab tab2 = mock(Tab.class);
        when(tab1.isIncognitoBranded()).thenReturn(true);
        when(tab1.isOffTheRecord()).thenReturn(true);
        TabModel incognitoModel = mock(TabModel.class);
        when(mSelector.getModel(true)).thenReturn(incognitoModel);
        when(incognitoModel.getCount()).thenReturn(5);
        List<Tab> tabs = Arrays.asList(tab1, tab2);
        AtomicBoolean callbackCalled = new AtomicBoolean(false);

        assertTrue(
                ChromeDragDropUtils.handleMultiTabDropInWindow(
                        mContext,
                        tabs,
                        mSelector,
                        DEST_WINDOW_ID,
                        DragDropType.TAB_STRIP_TO_CONTENT,
                        () -> 0,
                        index -> callbackCalled.set(true)));
        verify(mOrchestrator)
                .moveTabsToWindowByIdChecked(DEST_WINDOW_ID, tabs, 5, Tab.INVALID_TAB_ID, true);
        assertFalse(callbackCalled.get());
        assertLatestToastEquals(mContext.getString(R.string.tab_dropped_different_model));
        histogramWatcher.assertExpected();
    }

    @Test
    public void testHandleGroupDropInWindow_mhtmlBlockedShowsToastAndRecordsResult() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.DragDrop.TabGroup.FromStrip.Result",
                                DragDropResult.IGNORED_MHTML_TAB)
                        .expectNoRecords("Android.DragDrop.TabGroup.Type")
                        .build();
        String mhtmlTitle = "offline.mhtml";
        TabGroupMetadata metadata = createGroupMetadata(mhtmlTitle, /* isIncognito= */ false);

        assertFalse(
                ChromeDragDropUtils.handleGroupDropInWindow(
                        mContext,
                        metadata,
                        mSelector,
                        DEST_WINDOW_ID,
                        DragDropType.TAB_STRIP_TO_CONTENT,
                        () -> 0));
        verifyNoInteractions(mOrchestrator);
        assertLatestToastEquals(mContext.getString(R.string.tab_cannot_be_moved, mhtmlTitle));
        histogramWatcher.assertExpected();
    }

    @Test
    public void testHandleGroupDropInWindow_rejectedWhenIncognitoOpensAsWindow() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        when(mCurrentModel.isIncognitoBranded()).thenReturn(true);
        TabGroupMetadata metadata = createGroupMetadata(null, /* isIncognito= */ false);

        assertFalse(
                ChromeDragDropUtils.handleGroupDropInWindow(
                        mContext,
                        metadata,
                        mSelector,
                        DEST_WINDOW_ID,
                        DragDropType.TAB_STRIP_TO_TAB_STRIP,
                        () -> 0));
        verifyNoInteractions(mOrchestrator);
    }

    @Test
    public void testHandleGroupDropInWindow_sameModelReparentsAtSuppliedIndex() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.DragDrop.TabGroup.Type", DragDropType.TAB_STRIP_TO_TAB_STRIP);
        TabGroupMetadata metadata = createGroupMetadata(null, /* isIncognito= */ false);

        assertTrue(
                ChromeDragDropUtils.handleGroupDropInWindow(
                        mContext,
                        metadata,
                        mSelector,
                        DEST_WINDOW_ID,
                        DragDropType.TAB_STRIP_TO_TAB_STRIP,
                        () -> 1));
        verify(mOrchestrator)
                .moveTabGroupToWindowByIdChecked(
                        DEST_WINDOW_ID, metadata, 1, /* bringToFront= */ true);
        assertNull(ShadowToast.getLatestToast());
        histogramWatcher.assertExpected();
    }

    @Test
    public void testHandleGroupDropInWindow_crossModelAppendsAndShowsToast() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.DragDrop.TabGroup.Type", DragDropType.TAB_STRIP_TO_CONTENT);
        TabModel incognitoModel = mock(TabModel.class);
        when(mSelector.getModel(true)).thenReturn(incognitoModel);
        when(incognitoModel.getCount()).thenReturn(3);
        TabGroupMetadata metadata = createGroupMetadata(null, /* isIncognito= */ true);

        assertTrue(
                ChromeDragDropUtils.handleGroupDropInWindow(
                        mContext,
                        metadata,
                        mSelector,
                        DEST_WINDOW_ID,
                        DragDropType.TAB_STRIP_TO_CONTENT,
                        () -> 0));
        verify(mOrchestrator)
                .moveTabGroupToWindowByIdChecked(
                        DEST_WINDOW_ID, metadata, 3, /* bringToFront= */ true);
        assertLatestToastEquals(mContext.getString(R.string.tab_dropped_different_model));
        histogramWatcher.assertExpected();
    }

    private static TabGroupMetadata createGroupMetadata(String mhtmlTabTitle, boolean isIncognito) {
        return new TabGroupMetadata(
                /* selectedTabId= */ 0,
                /* sourceWindowId= */ 1,
                /* tabGroupId= */ null,
                /* tabIdsToUrls= */ new ArrayList<>(),
                /* tabGroupColor= */ 0,
                /* tabGroupTitle= */ "",
                mhtmlTabTitle,
                /* tabGroupCollapsed= */ false,
                isIncognito);
    }

    private static void assertLatestToastEquals(String expected) {
        assertNotNull(ShadowToast.getLatestToast());
        TextView toastView = (TextView) ShadowToast.getLatestToast().getView();
        assertEquals(expected, toastView.getText().toString());
    }

    private void testGetDragDropTypeFromIntent(
            @UrlIntentSource int intentSrc, @DragDropType int dragDropType) {
        Intent intent = new Intent();
        intent.putExtra(ChromeDragDropUtils.EXTRA_URL_DRAG_SOURCE, intentSrc);
        assertEquals(
                "The DragDropType should match.",
                dragDropType,
                ChromeDragDropUtils.getDragDropTypeFromIntent(intent));
    }
}
