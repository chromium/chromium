// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.IncognitoTabModelImpl.IncognitoTabModelDelegate;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;

import java.util.Collections;
import java.util.List;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.Supplier;

/** Unit tests for {@link IncognitoTabModelImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class IncognitoTabModelImplUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private IncognitoTabModelDelegate mIncognitoTabModelDelegate;
    @Mock private Profile mProfile;
    @Mock private IncognitoTabModelObserver mIncognitoTabModelObserver;
    @Mock private TabGroupObserver mMockTabGroupObserver;
    @Mock private TabCreator mTabCreator;

    private IncognitoTabModelImpl mIncognitoTabModel;
    private MockTabModel mMockTabModel;
    private Supplier<TabModelInternal> mTabModelSupplier;

    @Before
    public void setUp() {
        mMockTabModel = spy(new MockTabModel(mProfile, null));
        mTabModelSupplier = () -> mMockTabModel;
        mIncognitoTabModelDelegate =
                new IncognitoTabModelDelegate() {
                    @Override
                    public TabModelInternal createTabModel() {
                        return mTabModelSupplier.get();
                    }

                    @Override
                    public TabCreator getIncognitoTabCreator() {
                        return mTabCreator;
                    }
                };
        when(mProfile.isOffTheRecord()).thenReturn(true);

        mIncognitoTabModel = new IncognitoTabModelImpl(mIncognitoTabModelDelegate);
        mIncognitoTabModel.addIncognitoObserver(mIncognitoTabModelObserver);
    }

    @Test
    public void testOnIncognitoModelCreatedCalledBeforeWasFirstTabCreated() {
        MockTab tab = new MockTab(1, mProfile);
        mIncognitoTabModel.addTab(
                tab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);

        InOrder inOrder = inOrder(mIncognitoTabModelObserver, mMockTabModel);
        inOrder.verify(mIncognitoTabModelObserver).onIncognitoModelCreated();
        inOrder.verify(mMockTabModel)
                .addTab(tab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        inOrder.verify(mIncognitoTabModelObserver).wasFirstTabCreated();
        assertEquals(1, mMockTabModel.getCount());
    }

    @Test
    public void testTabGroupObserverAttachedToDelegate() {
        mIncognitoTabModel.addTabGroupObserver(mMockTabGroupObserver);

        MockTab tab = new MockTab(1, mProfile);
        mIncognitoTabModel.addTab(
                tab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);

        verify(mMockTabModel).addTabGroupObserver(mMockTabGroupObserver);
    }

    @Test
    public void testTabGroupObserverReattachedOnModelRecreation() {
        mIncognitoTabModel.addTabGroupObserver(mMockTabGroupObserver);

        // 1. Create model
        MockTab tab1 = new MockTab(1, mProfile);
        mIncognitoTabModel.addTab(
                tab1, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        verify(mMockTabModel).addTabGroupObserver(mMockTabGroupObserver);

        // 2. Destroy model (by removing last tab)
        mIncognitoTabModel.removeTab(tab1);
        // destroyIncognitoIfNecessary() is called, but implementation detail.

        // 3. Create new model
        MockTabModel newMockTabModel = spy(new MockTabModel(mProfile, null));
        mTabModelSupplier = () -> newMockTabModel;

        MockTab tab2 = new MockTab(2, mProfile);
        mIncognitoTabModel.addTab(
                tab2, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);

        verify(newMockTabModel).addTabGroupObserver(mMockTabGroupObserver);
    }

    @Test
    public void testActiveStateForwardedOnModelCreationAndRecreation() {
        mIncognitoTabModel.setActive(true);
        assertTrue(mIncognitoTabModel.isActiveModel());
        assertTrue(mMockTabModel.isActiveModel());

        MockTab tab1 = new MockTab(1, mProfile);
        mIncognitoTabModel.addTab(
                tab1, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        mIncognitoTabModel.removeTab(tab1);

        MockTabModel newMockTabModel = spy(new MockTabModel(mProfile, null));
        mTabModelSupplier = () -> newMockTabModel;

        MockTab tab2 = new MockTab(2, mProfile);
        mIncognitoTabModel.addTab(
                tab2, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);

        verify(newMockTabModel).setActive(true);
        assertTrue(newMockTabModel.isActiveModel());
    }

    @Test
    public void testDestroyDetachesDelegateAndClearsState() {
        TabModelObserver tabModelObserver = mock(TabModelObserver.class);
        Callback<Tab> currentTabObserver = (tab) -> {};
        Callback<List<Tab>> foregroundTabsObserver = (tabs) -> {};
        Callback<Integer> tabCountObserver = (count) -> {};
        mIncognitoTabModel.addObserver(tabModelObserver);
        mIncognitoTabModel.addTabGroupObserver(mMockTabGroupObserver);
        mIncognitoTabModel
                .getCurrentTabSupplier()
                .addSyncObserverAndPostIfNonNull(currentTabObserver);
        mIncognitoTabModel
                .getForegroundTabsSupplier()
                .addSyncObserverAndPostIfNonNull(foregroundTabsObserver);
        mIncognitoTabModel.getTabCountSupplier().addSyncObserverAndPostIfNonNull(tabCountObserver);

        MockTab tab = new MockTab(1, mProfile);
        mIncognitoTabModel.addTab(
                tab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        mIncognitoTabModel.setIndex(0, TabSelectionType.FROM_USER);

        assertTrue(mMockTabModel.getCurrentTabSupplier().hasObservers());
        assertTrue(mMockTabModel.getForegroundTabsSupplier().hasObservers());
        assertTrue(mMockTabModel.getTabCountSupplier().hasObservers());
        assertTrue(mIncognitoTabModel.getCurrentTabSupplier().hasObservers());
        assertTrue(mIncognitoTabModel.getForegroundTabsSupplier().hasObservers());
        assertTrue(mIncognitoTabModel.getTabCountSupplier().hasObservers());
        assertTrue(mIncognitoTabModel.hasObserversForTesting());
        assertEquals(tab, mIncognitoTabModel.getCurrentTabSupplier().get());
        assertEquals(1, mIncognitoTabModel.getTabCountSupplier().get().intValue());

        mIncognitoTabModel.destroy();

        verify(mMockTabModel).destroy();
        assertFalse(
                "Current tab supplier observer should be detached from delegate on destroy",
                mMockTabModel.getCurrentTabSupplier().hasObservers());
        assertFalse(
                "Foreground tabs supplier observer should be detached from delegate on destroy",
                mMockTabModel.getForegroundTabsSupplier().hasObservers());
        assertFalse(
                "Tab count supplier observer should be detached from delegate on destroy",
                mMockTabModel.getTabCountSupplier().hasObservers());
        assertEquals(
                "Delegate model should be reset to EmptyTabModel on destroy",
                TabModelType.EMPTY,
                mIncognitoTabModel.getTabModelType());
        assertFalse(
                "Current tab supplier should clear observers on destroy",
                mIncognitoTabModel.getCurrentTabSupplier().hasObservers());
        assertFalse(
                "Foreground tabs supplier should clear observers on destroy",
                mIncognitoTabModel.getForegroundTabsSupplier().hasObservers());
        assertFalse(
                "Tab count supplier should clear observers on destroy",
                mIncognitoTabModel.getTabCountSupplier().hasObservers());
        assertNull(
                "Current tab supplier should be cleared on destroy",
                mIncognitoTabModel.getCurrentTabSupplier().get());
        assertNull(
                "Foreground tabs supplier should be cleared on destroy",
                mIncognitoTabModel.getForegroundTabsSupplier().get());
        assertNull(
                "Tab count supplier should be cleared on destroy",
                mIncognitoTabModel.getTabCountSupplier().get());

        assertFalse(
                "Observer lists should be cleared on destroy",
                mIncognitoTabModel.hasObserversForTesting());
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testDestroyFromDidBecomeEmptyObserverDoesNotCrash() {
        TabModelInternal delegateModel = mock(TabModelInternal.class);
        when(delegateModel.getCurrentTabSupplier())
                .thenReturn(ObservableSuppliers.createNullable());
        when(delegateModel.getForegroundTabsSupplier())
                .thenReturn(ObservableSuppliers.createNonNull(Collections.emptyList()));
        when(delegateModel.getTabCountSupplier()).thenReturn(ObservableSuppliers.createNonNull(0));
        when(delegateModel.getComprehensiveModel()).thenReturn(delegateModel);
        when(delegateModel.getCount()).thenReturn(0);
        mTabModelSupplier = () -> delegateModel;

        AtomicBoolean didBecomeEmptyCalled = new AtomicBoolean();
        mIncognitoTabModel.addIncognitoObserver(
                new IncognitoTabModelObserver() {
                    @Override
                    public void didBecomeEmpty() {
                        didBecomeEmptyCalled.set(true);
                        mIncognitoTabModel.destroy();
                    }
                });

        mIncognitoTabModel.setActive(true);
        mIncognitoTabModel.setActive(false);

        assertTrue(didBecomeEmptyCalled.get());
        verify(delegateModel).destroy();
        assertEquals(TabModelType.EMPTY, mIncognitoTabModel.getTabModelType());
        assertFalse(mIncognitoTabModel.hasObserversForTesting());
    }
}
