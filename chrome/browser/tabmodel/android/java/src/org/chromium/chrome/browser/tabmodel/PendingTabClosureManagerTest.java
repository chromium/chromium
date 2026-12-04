// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;

import android.util.SparseIntArray;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureCallback;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/** Unit tests for {@link PendingTabClosureManager}. */
@RunWith(BaseRobolectricTestRunner.class)
public class PendingTabClosureManagerTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    private PendingTabClosureManager mPendingTabClosureManager;

    private static class FakeTabModel extends EmptyTabModel {
        private List<Tab> mTabs = new ArrayList<>();
        private int mIndex = TabModel.INVALID_TAB_INDEX;

        public FakeTabModel() {}

        public void setTabs(Tab[] tabs) {
            mTabs = new ArrayList<>(Arrays.asList(tabs));
        }

        public void clear() {
            mTabs.clear();
        }

        public void insertUndoneTabClosureAt(Tab tab, int insertIndex) {
            if (mIndex >= insertIndex) mIndex++;
            mTabs.add(insertIndex, tab);

            if (mIndex == INVALID_TAB_INDEX) {
                mIndex = insertIndex;
            }
        }

        @Override
        public int getCount() {
            return mTabs.size();
        }

        @Override
        public Tab getTabAt(int position) {
            return mTabs.get(position);
        }

        @Override
        public Tab getTabById(int tabId) {
            for (Tab tab : mTabs) {
                if (tab.getId() == tabId) return tab;
            }
            return null;
        }

        @Override
        public boolean isIncognito() {
            return false;
        }

        @Override
        public int indexOf(Tab tab) {
            return mTabs.indexOf(tab);
        }

        @Override
        public int index() {
            return mIndex;
        }

        @Override
        public boolean supportsPendingClosures() {
            return true;
        }
    }

    private class PendingClosureDelegate
            implements PendingTabClosureManager.PendingTabClosureDelegate {
        @Override
        public void insertUndoneTabClosureAt(Tab tab, int index) {
            mTabModel.insertUndoneTabClosureAt(tab, index);
        }

        @Override
        public void finalizeClosure(Tab tab, @TabClosingSource int closingSource) {}

        @Override
        public void notifyOnFinishingMultipleTabClosure(List<Tab> tabs) {}

        @Override
        public void notifyOnCancelingTabClosure(
                @Nullable UndoClosureCallback undoCallback, SparseIntArray oldToNewTabIds) {
            if (undoCallback != null) undoCallback.onUndo(oldToNewTabIds);
        }

        @Override
        public List<Tab> getAllTabs() {
            return new ArrayList<>(mTabModel.mTabs);
        }
    }

    FakeTabModel mTabModel;
    @Mock PendingClosureDelegate mDelegate;
    @Mock Profile mProfile;

    @Before
    public void setUp() {
        mTabModel = new FakeTabModel();
        mDelegate = spy(new PendingClosureDelegate());
        mPendingTabClosureManager = new PendingTabClosureManager(mTabModel, mDelegate);
    }

    @After
    public void tearDown() {
        mPendingTabClosureManager.destroy();
    }

    private void setupRewoundState(PendingTabClosureManager manager, Tab[] tabs) {
        manager.commitAllTabClosures();
        mTabModel.setTabs(tabs);
        manager.resetState();

        // Simulate initiating closing all tabs in the tab model.
        mTabModel.clear();
    }

    private void checkRewoundState(
            PendingTabClosureManager manager, Tab[] tabs, boolean ignoreClosing) {
        TabList rewoundList = manager.getRewoundList();
        Assert.assertEquals("Tab count not matching", tabs.length, rewoundList.getCount());
        for (int i = 0; i < tabs.length; i++) {
            if (!ignoreClosing) {
                Assert.assertTrue(manager.isClosurePending(tabs[i].getId()));
            }
            Assert.assertEquals(
                    "Tab at index " + Integer.toString(i) + " doesn't match.",
                    tabs[i],
                    rewoundList.getTabAt(i));
        }
    }

    /** Test that committing a single pending tab closure works. */
    @Test
    public void testCommitSingleTabEvent() {
        InOrder delegateInOrder = inOrder(mDelegate);
        Tab tab0 = new MockTab(0, mProfile);
        Tab[] tabList = new Tab[] {tab0};
        setupRewoundState(mPendingTabClosureManager, tabList);

        mPendingTabClosureManager.addTabClosureEvent(
                Arrays.asList(tabList),
                /* undoCallback= */ null,
                TabClosingSource.GRID_TAB_SWITCHER);
        checkRewoundState(mPendingTabClosureManager, tabList, false);

        mPendingTabClosureManager.commitTabClosure(tab0.getId());
        delegateInOrder
                .verify(mDelegate)
                .notifyOnFinishingMultipleTabClosure(eq(Arrays.asList(tabList)));
        delegateInOrder
                .verify(mDelegate)
                .finalizeClosure(eq(tab0), eq(TabClosingSource.GRID_TAB_SWITCHER));
        checkRewoundState(mPendingTabClosureManager, new Tab[] {}, false);
    }

    /** Test that cancelling a single pending tab closure works. */
    @Test
    public void testCancelSingleTabEvent() {
        InOrder delegateInOrder = inOrder(mDelegate);
        Tab tab0 = new MockTab(0, mProfile);
        Tab[] tabList = new Tab[] {tab0};
        setupRewoundState(mPendingTabClosureManager, tabList);

        mPendingTabClosureManager.addTabClosureEvent(
                Arrays.asList(tabList),
                /* undoCallback= */ null,
                TabClosingSource.GRID_TAB_SWITCHER);
        checkRewoundState(mPendingTabClosureManager, tabList, false);

        mPendingTabClosureManager.cancelTabClosure(tab0.getId());
        delegateInOrder.verify(mDelegate).insertUndoneTabClosureAt(eq(tab0), eq(0));
        // Still in rewound state as the tab continues to exist.
        checkRewoundState(mPendingTabClosureManager, tabList, true);
        Assert.assertFalse(mPendingTabClosureManager.isClosurePending(tab0.getId()));
    }

    @Test
    public void testCancelSingleTabEvent_WithUndoCallback() {
        InOrder delegateInOrder = inOrder(mDelegate);
        Tab tab0 = new MockTab(0, mProfile);
        Tab[] tabList = new Tab[] {tab0};
        setupRewoundState(mPendingTabClosureManager, tabList);

        UndoClosureCallback undoCallback = oldToNewTabIds -> {};
        mPendingTabClosureManager.addTabClosureEvent(
                Arrays.asList(tabList), undoCallback, TabClosingSource.GRID_TAB_SWITCHER);
        checkRewoundState(mPendingTabClosureManager, tabList, false);

        mPendingTabClosureManager.cancelTabClosure(tab0.getId());
        delegateInOrder.verify(mDelegate).insertUndoneTabClosureAt(eq(tab0), eq(0));
        // Still in rewound state as the tab continues to exist.
        checkRewoundState(mPendingTabClosureManager, tabList, true);
        ArgumentCaptor<SparseIntArray> oldToNewTabIdsCaptor =
                ArgumentCaptor.forClass(SparseIntArray.class);
        delegateInOrder
                .verify(mDelegate)
                .notifyOnCancelingTabClosure(eq(undoCallback), oldToNewTabIdsCaptor.capture());
        SparseIntArray oldToNewTabIds = oldToNewTabIdsCaptor.getValue();
        Assert.assertEquals(1, oldToNewTabIds.size());
        Assert.assertEquals(tab0.getId(), oldToNewTabIds.get(tab0.getId(), Tab.INVALID_TAB_ID));
    }

    /**
     * Test that committing a pending multiple tab closure works and is deferred until all tabs
     * commit.
     */
    @Test
    public void testCommitMultipleTabEvent() {
        InOrder delegateInOrder = inOrder(mDelegate);
        Tab tab0 = new MockTab(0, mProfile);
        Tab tab1 = new MockTab(1, mProfile);
        Tab[] tabList = new Tab[] {tab1, tab0};
        setupRewoundState(mPendingTabClosureManager, tabList);

        mPendingTabClosureManager.addTabClosureEvent(
                Arrays.asList(tabList),
                /* undoCallback= */ null,
                TabClosingSource.GRID_TAB_SWITCHER);
        checkRewoundState(mPendingTabClosureManager, tabList, false);

        mPendingTabClosureManager.commitTabClosure(tab0.getId());
        // No commits actually occur until later.
        checkRewoundState(mPendingTabClosureManager, tabList, false);
        mPendingTabClosureManager.commitTabClosure(tab1.getId());
        delegateInOrder
                .verify(mDelegate)
                .notifyOnFinishingMultipleTabClosure(eq(Arrays.asList(tabList)));
        delegateInOrder
                .verify(mDelegate)
                .finalizeClosure(eq(tab1), eq(TabClosingSource.GRID_TAB_SWITCHER));
        delegateInOrder
                .verify(mDelegate)
                .finalizeClosure(eq(tab0), eq(TabClosingSource.GRID_TAB_SWITCHER));
        checkRewoundState(mPendingTabClosureManager, new Tab[] {}, false);
    }

    /** Test that cancelling a pending multiple tab closure works and happens immediately. */
    @Test
    public void testCancelMultipleTabEvent() {
        InOrder delegateInOrder = inOrder(mDelegate);
        Tab tab0 = new MockTab(0, mProfile);
        Tab tab1 = new MockTab(1, mProfile);
        Tab[] tabList = new Tab[] {tab1, tab0};
        setupRewoundState(mPendingTabClosureManager, tabList);

        mPendingTabClosureManager.addTabClosureEvent(
                Arrays.asList(tabList),
                /* undoCallback= */ null,
                TabClosingSource.GRID_TAB_SWITCHER);
        checkRewoundState(mPendingTabClosureManager, tabList, false);

        mPendingTabClosureManager.cancelTabClosure(tab0.getId());
        delegateInOrder.verify(mDelegate).insertUndoneTabClosureAt(eq(tab0), eq(0));
        checkRewoundState(mPendingTabClosureManager, tabList, true);

        mPendingTabClosureManager.cancelTabClosure(tab1.getId());
        delegateInOrder.verify(mDelegate).insertUndoneTabClosureAt(eq(tab1), eq(0));
        checkRewoundState(mPendingTabClosureManager, tabList, true);
    }

    @Test
    public void testCancelMultipleTabEvent_WithUndoCallback() {
        InOrder delegateInOrder = inOrder(mDelegate);
        Tab tab0 = new MockTab(0, mProfile);
        Tab tab1 = new MockTab(1, mProfile);
        Tab[] tabList = new Tab[] {tab1, tab0};
        setupRewoundState(mPendingTabClosureManager, tabList);

        UndoClosureCallback undoCallback = oldToNewTabIds -> {};
        mPendingTabClosureManager.addTabClosureEvent(
                Arrays.asList(tabList), undoCallback, TabClosingSource.GRID_TAB_SWITCHER);
        checkRewoundState(mPendingTabClosureManager, tabList, false);

        mPendingTabClosureManager.cancelTabClosure(tab0.getId());
        delegateInOrder.verify(mDelegate).insertUndoneTabClosureAt(eq(tab0), eq(0));
        checkRewoundState(mPendingTabClosureManager, tabList, true);

        mPendingTabClosureManager.cancelTabClosure(tab1.getId());
        delegateInOrder.verify(mDelegate).insertUndoneTabClosureAt(eq(tab1), eq(0));
        ArgumentCaptor<SparseIntArray> oldToNewTabIdsCaptor =
                ArgumentCaptor.forClass(SparseIntArray.class);
        delegateInOrder
                .verify(mDelegate)
                .notifyOnCancelingTabClosure(eq(undoCallback), oldToNewTabIdsCaptor.capture());
        SparseIntArray oldToNewTabIds = oldToNewTabIdsCaptor.getValue();
        Assert.assertEquals(2, oldToNewTabIds.size());
        Assert.assertEquals(tab0.getId(), oldToNewTabIds.get(tab0.getId(), Tab.INVALID_TAB_ID));
        Assert.assertEquals(tab1.getId(), oldToNewTabIds.get(tab1.getId(), Tab.INVALID_TAB_ID));
        checkRewoundState(mPendingTabClosureManager, tabList, true);
    }

    @Test
    public void testPartialCommitThenCancel() {
        InOrder delegateInOrder = inOrder(mDelegate);
        Tab tab0 = new MockTab(0, mProfile);
        Tab tab1 = new MockTab(1, mProfile);
        Tab[] tabList = new Tab[] {tab1, tab0};
        setupRewoundState(mPendingTabClosureManager, tabList);

        mPendingTabClosureManager.addTabClosureEvent(
                Arrays.asList(tabList),
                /* undoCallback= */ null,
                TabClosingSource.GRID_TAB_SWITCHER);
        checkRewoundState(mPendingTabClosureManager, tabList, false);

        mPendingTabClosureManager.commitTabClosure(tab0.getId());
        checkRewoundState(mPendingTabClosureManager, tabList, false);

        mPendingTabClosureManager.cancelTabClosure(tab1.getId());
        delegateInOrder.verify(mDelegate).insertUndoneTabClosureAt(eq(tab1), eq(0));
        delegateInOrder.verify(mDelegate).notifyOnFinishingMultipleTabClosure(eq(List.of(tab0)));
        delegateInOrder
                .verify(mDelegate)
                .finalizeClosure(eq(tab0), eq(TabClosingSource.GRID_TAB_SWITCHER));
        checkRewoundState(mPendingTabClosureManager, new Tab[] {tab1}, true);
        Assert.assertFalse(mPendingTabClosureManager.isClosurePending(tab1.getId()));
    }

    @Test
    public void testPartialCommitThenCancel_WithUndoCallback() {
        InOrder delegateInOrder = inOrder(mDelegate);
        Tab tab0 = new MockTab(0, mProfile);
        Tab tab1 = new MockTab(1, mProfile);
        Tab[] tabList = new Tab[] {tab1, tab0};
        setupRewoundState(mPendingTabClosureManager, tabList);

        UndoClosureCallback undoCallback = oldToNewTabIds -> {};
        mPendingTabClosureManager.addTabClosureEvent(
                Arrays.asList(tabList), undoCallback, TabClosingSource.GRID_TAB_SWITCHER);
        checkRewoundState(mPendingTabClosureManager, tabList, false);

        mPendingTabClosureManager.commitTabClosure(tab0.getId());
        checkRewoundState(mPendingTabClosureManager, tabList, false);

        mPendingTabClosureManager.cancelTabClosure(tab1.getId());
        delegateInOrder.verify(mDelegate).insertUndoneTabClosureAt(eq(tab1), eq(0));
        delegateInOrder.verify(mDelegate).notifyOnFinishingMultipleTabClosure(eq(List.of(tab0)));
        delegateInOrder
                .verify(mDelegate)
                .finalizeClosure(eq(tab0), eq(TabClosingSource.GRID_TAB_SWITCHER));
        ArgumentCaptor<SparseIntArray> oldToNewTabIdsCaptor =
                ArgumentCaptor.forClass(SparseIntArray.class);
        delegateInOrder
                .verify(mDelegate)
                .notifyOnCancelingTabClosure(eq(undoCallback), oldToNewTabIdsCaptor.capture());
        SparseIntArray oldToNewTabIds = oldToNewTabIdsCaptor.getValue();
        Assert.assertEquals(1, oldToNewTabIds.size());
        Assert.assertEquals(tab1.getId(), oldToNewTabIds.get(tab1.getId(), Tab.INVALID_TAB_ID));
        checkRewoundState(mPendingTabClosureManager, new Tab[] {tab1}, true);
        Assert.assertFalse(mPendingTabClosureManager.isClosurePending(tab1.getId()));
    }

    @Test
    public void testPartialCancelThenCommit() {
        InOrder delegateInOrder = inOrder(mDelegate);
        Tab tab0 = new MockTab(0, mProfile);
        Tab tab1 = new MockTab(1, mProfile);
        Tab[] tabList = new Tab[] {tab1, tab0};
        setupRewoundState(mPendingTabClosureManager, tabList);

        mPendingTabClosureManager.addTabClosureEvent(
                Arrays.asList(tabList),
                /* undoCallback= */ null,
                TabClosingSource.GRID_TAB_SWITCHER);
        checkRewoundState(mPendingTabClosureManager, tabList, false);

        mPendingTabClosureManager.cancelTabClosure(tab0.getId());
        checkRewoundState(mPendingTabClosureManager, tabList, true);
        Assert.assertFalse(mPendingTabClosureManager.isClosurePending(tab0.getId()));
        Assert.assertTrue(mPendingTabClosureManager.isClosurePending(tab1.getId()));
        delegateInOrder.verify(mDelegate).insertUndoneTabClosureAt(eq(tab0), eq(0));

        mPendingTabClosureManager.commitTabClosure(tab1.getId());
        delegateInOrder.verify(mDelegate).notifyOnFinishingMultipleTabClosure(eq(List.of(tab1)));
        delegateInOrder
                .verify(mDelegate)
                .finalizeClosure(eq(tab1), eq(TabClosingSource.GRID_TAB_SWITCHER));
        checkRewoundState(mPendingTabClosureManager, new Tab[] {tab0}, true);
        Assert.assertFalse(mPendingTabClosureManager.isClosurePending(tab0.getId()));
    }

    @Test
    public void testCommitAndCancelMultipleEventsOutOfOrder() {
        InOrder delegateInOrder = inOrder(mDelegate);
        Tab tab0 = new MockTab(0, mProfile);
        Tab tab1 = new MockTab(1, mProfile);
        Tab tab2 = new MockTab(2, mProfile);
        Tab tab3 = new MockTab(3, mProfile);
        Tab tab4 = new MockTab(4, mProfile);
        Tab[] tabList = new Tab[] {tab0, tab1, tab2, tab3, tab4};
        setupRewoundState(mPendingTabClosureManager, tabList);

        mPendingTabClosureManager.addTabClosureEvent(
                Collections.singletonList(tab0),
                /* undoCallback= */ null,
                TabClosingSource.GRID_TAB_SWITCHER);
        mPendingTabClosureManager.addTabClosureEvent(
                Arrays.asList(new Tab[] {tab2, tab4}),
                /* undoCallback= */ null,
                TabClosingSource.GRID_TAB_SWITCHER);
        mPendingTabClosureManager.addTabClosureEvent(
                Arrays.asList(new Tab[] {tab1, tab3}),
                /* undoCallback= */ null,
                TabClosingSource.GRID_TAB_SWITCHER);
        checkRewoundState(mPendingTabClosureManager, tabList, false);

        mPendingTabClosureManager.cancelTabClosure(tab3.getId());
        checkRewoundState(mPendingTabClosureManager, tabList, true);
        delegateInOrder.verify(mDelegate).insertUndoneTabClosureAt(eq(tab3), eq(0));

        mPendingTabClosureManager.commitTabClosure(tab2.getId());
        // No commits actually occur until all tabs are committed.
        checkRewoundState(mPendingTabClosureManager, tabList, true);

        tabList = new Tab[] {tab0, tab1, tab3};
        mPendingTabClosureManager.commitTabClosure(tab4.getId());
        checkRewoundState(mPendingTabClosureManager, tabList, true);
        delegateInOrder
                .verify(mDelegate)
                .notifyOnFinishingMultipleTabClosure(eq(Arrays.asList(new Tab[] {tab2, tab4})));
        delegateInOrder
                .verify(mDelegate)
                .finalizeClosure(eq(tab2), eq(TabClosingSource.GRID_TAB_SWITCHER));
        delegateInOrder
                .verify(mDelegate)
                .finalizeClosure(eq(tab4), eq(TabClosingSource.GRID_TAB_SWITCHER));

        mPendingTabClosureManager.cancelTabClosure(tab1.getId());
        checkRewoundState(mPendingTabClosureManager, tabList, true);
        delegateInOrder.verify(mDelegate).insertUndoneTabClosureAt(eq(tab1), eq(0));

        mPendingTabClosureManager.commitTabClosure(tab0.getId());
        delegateInOrder
                .verify(mDelegate)
                .notifyOnFinishingMultipleTabClosure(eq(Collections.singletonList(tab0)));
        delegateInOrder
                .verify(mDelegate)
                .finalizeClosure(eq(tab0), eq(TabClosingSource.GRID_TAB_SWITCHER));
        checkRewoundState(mPendingTabClosureManager, new Tab[] {tab1, tab3}, true);
    }

    /**
     * Test that {@link PendingTabClosureManager#commitAllTabClosures()} commits all tabs queued
     * except for tabs that have been undone already.
     */
    @Test
    public void testCommitAllClosures() {
        InOrder delegateInOrder = inOrder(mDelegate);
        Tab tab0 = new MockTab(0, mProfile);
        Tab tab1 = new MockTab(1, mProfile);
        Tab tab2 = new MockTab(2, mProfile);
        Tab tab3 = new MockTab(3, mProfile);
        Tab tab4 = new MockTab(4, mProfile);
        Tab tab5 = new MockTab(5, mProfile);
        Tab[] tabList = new Tab[] {tab0, tab1, tab2, tab3, tab4, tab5};
        setupRewoundState(mPendingTabClosureManager, tabList);

        mPendingTabClosureManager.addTabClosureEvent(
                Collections.singletonList(tab0),
                /* undoCallback= */ null,
                TabClosingSource.GRID_TAB_SWITCHER);
        mPendingTabClosureManager.addTabClosureEvent(
                Arrays.asList(new Tab[] {tab1, tab4}),
                /* undoCallback= */ null,
                TabClosingSource.GRID_TAB_SWITCHER);
        mPendingTabClosureManager.addTabClosureEvent(
                Collections.singletonList(tab2),
                /* undoCallback= */ null,
                TabClosingSource.GRID_TAB_SWITCHER);
        mPendingTabClosureManager.addTabClosureEvent(
                Arrays.asList(new Tab[] {tab3, tab5}),
                /* undoCallback= */ null,
                TabClosingSource.GRID_TAB_SWITCHER);
        checkRewoundState(mPendingTabClosureManager, tabList, false);

        mPendingTabClosureManager.commitTabClosure(tab1.getId());
        // No commits actually occur until all tabs are committed.
        checkRewoundState(mPendingTabClosureManager, tabList, false);

        tabList = new Tab[] {tab0, tab1, tab3, tab4, tab5};
        // Fully close tab 2.
        mPendingTabClosureManager.commitTabClosure(tab2.getId());
        checkRewoundState(mPendingTabClosureManager, tabList, false);
        delegateInOrder
                .verify(mDelegate)
                .notifyOnFinishingMultipleTabClosure(eq(Collections.singletonList(tab2)));
        delegateInOrder
                .verify(mDelegate)
                .finalizeClosure(eq(tab2), eq(TabClosingSource.GRID_TAB_SWITCHER));

        // Restore tab 5.
        mPendingTabClosureManager.cancelTabClosure(tab5.getId());
        checkRewoundState(mPendingTabClosureManager, tabList, true);
        delegateInOrder.verify(mDelegate).insertUndoneTabClosureAt(eq(tab5), eq(0));

        mPendingTabClosureManager.commitAllTabClosures();
        delegateInOrder
                .verify(mDelegate)
                .notifyOnFinishingMultipleTabClosure(eq(Collections.singletonList(tab0)));
        delegateInOrder
                .verify(mDelegate)
                .finalizeClosure(eq(tab0), eq(TabClosingSource.GRID_TAB_SWITCHER));
        delegateInOrder
                .verify(mDelegate)
                .notifyOnFinishingMultipleTabClosure(eq(Arrays.asList(new Tab[] {tab1, tab4})));
        delegateInOrder
                .verify(mDelegate)
                .finalizeClosure(eq(tab1), eq(TabClosingSource.GRID_TAB_SWITCHER));
        delegateInOrder
                .verify(mDelegate)
                .finalizeClosure(eq(tab4), eq(TabClosingSource.GRID_TAB_SWITCHER));
        delegateInOrder
                .verify(mDelegate)
                .notifyOnFinishingMultipleTabClosure(eq(Collections.singletonList(tab3)));
        delegateInOrder
                .verify(mDelegate)
                .finalizeClosure(eq(tab3), eq(TabClosingSource.GRID_TAB_SWITCHER));
        checkRewoundState(mPendingTabClosureManager, new Tab[] {tab5}, true);
    }

    /**
     * Test that {@link PendingTabClosureManager#openMostRecentlyClosedEntry()} undoes all tabs in
     * the most recent event even if some are ready to commit.
     */
    @Test
    public void testOpenMostRecentlyClosedWithCommit() {
        InOrder delegateInOrder = inOrder(mDelegate);
        Tab tab0 = new MockTab(0, mProfile);
        Tab tab1 = new MockTab(1, mProfile);
        Tab tab2 = new MockTab(2, mProfile);
        Tab tab3 = new MockTab(3, mProfile);
        Tab[] tabList = new Tab[] {tab0, tab1, tab2, tab3};
        setupRewoundState(mPendingTabClosureManager, tabList);

        mPendingTabClosureManager.addTabClosureEvent(
                Collections.singletonList(tab0),
                /* undoCallback= */ null,
                TabClosingSource.GRID_TAB_SWITCHER);
        mPendingTabClosureManager.addTabClosureEvent(
                Arrays.asList(new Tab[] {tab1, tab2, tab3}),
                /* undoCallback= */ null,
                TabClosingSource.GRID_TAB_SWITCHER);
        checkRewoundState(mPendingTabClosureManager, tabList, false);

        mPendingTabClosureManager.commitTabClosure(tab1.getId());
        // No commits actually occur until all tabs are committed.
        checkRewoundState(mPendingTabClosureManager, tabList, false);

        // Restore entry as a whole.
        mPendingTabClosureManager.openMostRecentlyClosedEntry();
        delegateInOrder.verify(mDelegate).insertUndoneTabClosureAt(eq(tab1), eq(0));
        delegateInOrder.verify(mDelegate).insertUndoneTabClosureAt(eq(tab2), eq(1));
        delegateInOrder.verify(mDelegate).insertUndoneTabClosureAt(eq(tab3), eq(2));
        checkRewoundState(mPendingTabClosureManager, tabList, true);
    }

    /**
     * Test that {@link PendingTabClosureManager#openMostRecentlyClosedEntry()} undoes all tabs in
     * the most recent event except those already undone..
     */
    @Test
    public void testOpenMostRecentlyClosedWithClose() {
        InOrder delegateInOrder = inOrder(mDelegate);
        Tab tab0 = new MockTab(0, mProfile);
        Tab tab1 = new MockTab(1, mProfile);
        Tab tab2 = new MockTab(2, mProfile);
        Tab tab3 = new MockTab(3, mProfile);
        Tab[] tabList = new Tab[] {tab0, tab1, tab2, tab3};
        setupRewoundState(mPendingTabClosureManager, tabList);

        mPendingTabClosureManager.addTabClosureEvent(
                Collections.singletonList(tab0),
                /* undoCallback= */ null,
                TabClosingSource.GRID_TAB_SWITCHER);
        mPendingTabClosureManager.addTabClosureEvent(
                Arrays.asList(new Tab[] {tab1, tab2, tab3}),
                /* undoCallback= */ null,
                TabClosingSource.GRID_TAB_SWITCHER);
        checkRewoundState(mPendingTabClosureManager, tabList, false);

        // Restore tab 2.
        mPendingTabClosureManager.cancelTabClosure(tab2.getId());
        checkRewoundState(mPendingTabClosureManager, tabList, true);
        delegateInOrder.verify(mDelegate).insertUndoneTabClosureAt(eq(tab2), eq(0));

        // Restore entry as a whole.
        mPendingTabClosureManager.openMostRecentlyClosedEntry();
        delegateInOrder.verify(mDelegate).insertUndoneTabClosureAt(eq(tab1), eq(0));
        delegateInOrder.verify(mDelegate).insertUndoneTabClosureAt(eq(tab3), eq(2));
        checkRewoundState(mPendingTabClosureManager, tabList, true);
    }

    @Test
    public void testNotifyTabAdded() {
        Tab tab0 = new MockTab(0, mProfile);
        mPendingTabClosureManager.notifyTabAdded(tab0, 0);

        TabList rewoundList = mPendingTabClosureManager.getRewoundList();
        Assert.assertEquals(1, rewoundList.getCount());
        Assert.assertEquals(tab0, rewoundList.getTabAt(0));

        verify(mDelegate, never()).getAllTabs();
    }

    @Test
    public void testNotifyTabRemoved_PreservesOtherPendingClosures() {
        // Arrange: Simulate adding three tabs (tab0, tab1, tab2), then closing tab1 with undo
        // enabled so it leaves mTabModel while remaining tracked as a pending closure.
        var tab0 = new MockTab(0, mProfile);
        var tab1 = new MockTab(1, mProfile);
        var tab2 = new MockTab(2, mProfile);
        mTabModel.setTabs(new Tab[] {tab0, tab1, tab2});
        mPendingTabClosureManager.notifyTabAdded(tab0, 0);
        mPendingTabClosureManager.notifyTabAdded(tab1, 1);
        mPendingTabClosureManager.notifyTabAdded(tab2, 2);
        mTabModel.setTabs(new Tab[] {tab0, tab2});
        mPendingTabClosureManager.addTabClosureEvent(
                Collections.singletonList(tab1),
                /* undoCallback= */ null,
                TabClosingSource.GRID_TAB_SWITCHER);

        // Act: Simulate removing tab0 without a pending closure (e.g., detaching it for
        // reparenting).
        mTabModel.setTabs(new Tab[] {tab2});
        mPendingTabClosureManager.notifyTabRemoved(tab0);

        // Assert:
        checkRewoundState(
                mPendingTabClosureManager, new Tab[] {tab1, tab2}, /* ignoreClosing= */ true);
        Assert.assertTrue(mPendingTabClosureManager.hasPendingClosures());
        Assert.assertFalse(mPendingTabClosureManager.isClosurePending(tab0.getId()));
        Assert.assertTrue(mPendingTabClosureManager.isClosurePending(tab1.getId()));
    }

    @Test
    public void testIsClosurePending_ShortCircuitsWhenNoPendingClosures() {
        FakeTabModel spyTabModel = spy(new FakeTabModel());
        PendingTabClosureManager manager = new PendingTabClosureManager(spyTabModel, mDelegate);
        Tab tab0 = new MockTab(0, mProfile);
        spyTabModel.setTabs(new Tab[] {tab0});
        manager.resetState();

        Assert.assertFalse(manager.isClosurePending(tab0.getId()));
        verify(spyTabModel, never()).getTabById(tab0.getId());
        manager.destroy();
    }
}
