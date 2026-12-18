// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multiwindow;

import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.tabmodel.HeadlessTabModelSelectorImpl;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;

/** Unit tests for {@link MultiInstanceHeadlessTabModelObserver}. */
@RunWith(BaseRobolectricTestRunner.class)
public class MultiInstanceHeadlessTabModelObserverUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private static final int WINDOW_ID = 2;

    @Mock private HeadlessTabModelSelectorImpl mTabModelSelector;
    @Mock private TabModel mNormalTabModel;
    @Mock private TabModel mIncognitoTabModel;
    @Mock private TabWindowManager mTabWindowManager;

    private MultiInstanceHeadlessTabModelObserver mObserver;

    @Before
    public void setUp() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        ChromeMultiInstancePersistentStore.ensureInitialized();
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);

        when(mTabModelSelector.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.createMonotonic(mNormalTabModel));

        mObserver =
                new MultiInstanceHeadlessTabModelObserver(
                        mTabModelSelector, WINDOW_ID, ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
    }

    private void setupTabCounts(int normalCount, int incognitoCount) {
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabModelSelector.getModel(/* incognito= */ false)).thenReturn(mNormalTabModel);
        when(mTabModelSelector.getModel(/* incognito= */ true)).thenReturn(mIncognitoTabModel);
        when(mNormalTabModel.getCount()).thenReturn(normalCount);
        when(mIncognitoTabModel.getCount()).thenReturn(incognitoCount);
    }

    @After
    public void tearDown() {
        ChromeMultiInstancePersistentStore.resetForTesting();
    }

    @Test
    public void testTabsRemaining_doesNotShutdown() {
        setupTabCounts(/* normalCount= */ 1, /* incognitoCount= */ 0);

        ChromeMultiInstancePersistentStore.writeLastAccessedTime(WINDOW_ID);

        mObserver.tabRemoved(/* tab= */ null);

        Assert.assertTrue(ChromeMultiInstancePersistentStore.hasInstance(WINDOW_ID));
        Assert.assertEquals(1, ChromeMultiInstancePersistentStore.readNormalTabCount(WINDOW_ID));
        Assert.assertEquals(0, ChromeMultiInstancePersistentStore.readIncognitoTabCount(WINDOW_ID));
    }

    @Test
    public void testNoTabsRemaining_shutdownHeadless() {
        setupTabCounts(/* normalCount= */ 0, /* incognitoCount= */ 0);

        ChromeMultiInstancePersistentStore.writeLastAccessedTime(WINDOW_ID);
        ChromeMultiInstancePersistentStore.writeTabCount(
                WINDOW_ID, /* normalTabCount= */ 1, /* incognitoTabCount= */ 0);
        Assert.assertTrue(ChromeMultiInstancePersistentStore.hasInstance(WINDOW_ID));

        mObserver.tabRemoved(/* tab= */ null);

        // Defer shutdown is posted to UI thread.
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        Assert.assertFalse(ChromeMultiInstancePersistentStore.hasInstance(WINDOW_ID));
    }

    @Test
    public void testNoNormalTabsRemaining_persistedIncognitoTabs_keepsInstance() {
        setupTabCounts(/* normalCount= */ 0, /* incognitoCount= */ 0);

        ChromeMultiInstancePersistentStore.writeLastAccessedTime(WINDOW_ID);
        ChromeMultiInstancePersistentStore.writeTabCount(
                WINDOW_ID, /* normalTabCount= */ 1, /* incognitoTabCount= */ 1);
        ChromeMultiInstancePersistentStore.writeActiveTabUrl(WINDOW_ID, "https://example.com/");
        ChromeMultiInstancePersistentStore.writeActiveTabTitle(WINDOW_ID, "Example");

        mObserver.tabRemoved(/* tab= */ null);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        // Headless selectors do not restore incognito tabs, so the window must not be cleared.
        Assert.assertTrue(ChromeMultiInstancePersistentStore.hasInstance(WINDOW_ID));
        Assert.assertEquals(0, ChromeMultiInstancePersistentStore.readNormalTabCount(WINDOW_ID));
        Assert.assertEquals(1, ChromeMultiInstancePersistentStore.readIncognitoTabCount(WINDOW_ID));
        Assert.assertEquals("", ChromeMultiInstancePersistentStore.readActiveTabUrl(WINDOW_ID));
        Assert.assertEquals("", ChromeMultiInstancePersistentStore.readActiveTabTitle(WINDOW_ID));
    }

    @Test
    public void testNoNormalTabsRemaining_noPersistedIncognitoTabCount_keepsInstance() {
        setupTabCounts(/* normalCount= */ 0, /* incognitoCount= */ 0);

        ChromeMultiInstancePersistentStore.writeLastAccessedTime(WINDOW_ID);

        mObserver.tabRemoved(/* tab= */ null);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        // An unknown incognito tab count fails safe and keeps the window.
        Assert.assertTrue(ChromeMultiInstancePersistentStore.hasInstance(WINDOW_ID));
        Assert.assertFalse(ChromeMultiInstancePersistentStore.hasIncognitoTabCount(WINDOW_ID));
    }

    @Test
    public void testDidAddTab() {
        setupTabCounts(/* normalCount= */ 2, /* incognitoCount= */ 0);

        ChromeMultiInstancePersistentStore.writeLastAccessedTime(WINDOW_ID);
        ChromeMultiInstancePersistentStore.writeTabCount(
                WINDOW_ID, /* normalTabCount= */ 1, /* incognitoTabCount= */ 1);

        mObserver.didAddTab(
                /* tab= */ null,
                /* type= */ 0,
                /* creationState= */ 0,
                /* markedForSelection= */ false);

        Assert.assertTrue(ChromeMultiInstancePersistentStore.hasInstance(WINDOW_ID));
        Assert.assertEquals(2, ChromeMultiInstancePersistentStore.readNormalTabCount(WINDOW_ID));
        // Headless selectors do not restore incognito tabs, so the persisted count is kept.
        Assert.assertEquals(1, ChromeMultiInstancePersistentStore.readIncognitoTabCount(WINDOW_ID));
    }

    @Test
    public void testOnFinishingTabClosure() {
        setupTabCounts(/* normalCount= */ 1, /* incognitoCount= */ 0);

        ChromeMultiInstancePersistentStore.writeLastAccessedTime(WINDOW_ID);
        ChromeMultiInstancePersistentStore.writeTabCount(
                WINDOW_ID, /* normalTabCount= */ 2, /* incognitoTabCount= */ 1);

        mObserver.onFinishingTabClosure(/* tab= */ null, /* closingSource= */ 0);

        Assert.assertTrue(ChromeMultiInstancePersistentStore.hasInstance(WINDOW_ID));
        Assert.assertEquals(1, ChromeMultiInstancePersistentStore.readNormalTabCount(WINDOW_ID));
        Assert.assertEquals(1, ChromeMultiInstancePersistentStore.readIncognitoTabCount(WINDOW_ID));
    }

    @Test
    public void testTabRemoved_noPersistedIncognitoTabCount_staysUnknown() {
        setupTabCounts(/* normalCount= */ 1, /* incognitoCount= */ 0);

        ChromeMultiInstancePersistentStore.writeLastAccessedTime(WINDOW_ID);

        mObserver.tabRemoved(/* tab= */ null);

        Assert.assertEquals(1, ChromeMultiInstancePersistentStore.readNormalTabCount(WINDOW_ID));
        // An unknown incognito tab count must not become a known count of 0.
        Assert.assertFalse(ChromeMultiInstancePersistentStore.hasIncognitoTabCount(WINDOW_ID));
    }

    @Test
    public void testTabStateNotInitialized() {
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(false);

        ChromeMultiInstancePersistentStore.writeLastAccessedTime(WINDOW_ID);

        mObserver.tabRemoved(/* tab= */ null);

        verify(mNormalTabModel, never()).getCount();
        verify(mIncognitoTabModel, never()).getCount();
        Assert.assertTrue(ChromeMultiInstancePersistentStore.hasInstance(WINDOW_ID));
    }
}
