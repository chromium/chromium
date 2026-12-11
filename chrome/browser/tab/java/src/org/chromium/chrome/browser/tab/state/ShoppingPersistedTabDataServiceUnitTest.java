// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab.state;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

import java.util.Arrays;
import java.util.Collections;
import java.util.HashSet;
import java.util.Set;
import java.util.concurrent.atomic.AtomicBoolean;

/** Unit tests for {@link ShoppingPersistedTabDataService}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ShoppingPersistedTabDataServiceUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Profile mProfile;
    @Mock private Profile mAnotherProfile;
    @Mock private Profile mOffTheRecordProfile;

    private ShoppingPersistedTabDataService mService;

    private final PrefService mPrefService = PrefService.createForTesting();

    @Before
    public void setUp() {
        lenient().when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        lenient().when(mAnotherProfile.getOriginalProfile()).thenReturn(mAnotherProfile);
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);
        UserPrefs.setPrefServiceForTesting(mAnotherProfile, PrefService.createForTesting());
        mService = new ShoppingPersistedTabDataService(mProfile);
    }

    @After
    public void tearDown() {
        ProfileManager.onProfileDestroyed(mProfile);
        ProfileManager.onProfileDestroyed(mAnotherProfile);
        mService.destroy();
    }

    @Test
    public void testGetForProfile_ReusesAndClearsOnProfileDestroyed() {
        ShoppingPersistedTabDataService service =
                ShoppingPersistedTabDataService.getForProfile(mProfile);
        assertSame(service, ShoppingPersistedTabDataService.getForProfile(mProfile));

        assertNotSame(service, ShoppingPersistedTabDataService.getForProfile(mAnotherProfile));

        ProfileManager.onProfileDestroyed(mProfile);
        assertNotSame(service, ShoppingPersistedTabDataService.getForProfile(mProfile));
    }

    @Test
    public void testInitialize_PopulatesTabsAndIgnoresSubsequentCalls() {
        Tab tab1 = createTab(1);
        Tab tab2 = createTab(2);

        assertFalse(mService.isInitialized());
        mService.initialize(new HashSet<>(Collections.singletonList(tab1)));

        assertTrue(mService.isInitialized());
        assertEquals(
                new HashSet<>(Collections.singletonList(tab1)),
                mService.getTabsWithPriceDropForTesting());

        mService.initialize(new HashSet<>(Arrays.asList(tab1, tab2)));
        assertEquals(
                new HashSet<>(Collections.singletonList(tab1)),
                mService.getTabsWithPriceDropForTesting());
    }

    @Test
    public void testNotifyPriceDropStatus_AddsAndRemovesTab() {
        Tab tab = createTab(10);
        Set<Tab> expectedTabs = new HashSet<>(Collections.singletonList(tab));

        mService.notifyPriceDropStatus(tab, true);
        assertTrue(mService.isInitialized());
        assertEquals(expectedTabs, mService.getTabsWithPriceDropForTesting());
        assertTrue(mService.getPersistedTabIdsWithPriceDrop().contains(tab.getId()));

        mService.notifyPriceDropStatus(tab, false);
        assertTrue(mService.getTabsWithPriceDropForTesting().isEmpty());
        assertFalse(mService.getPersistedTabIdsWithPriceDrop().contains(tab.getId()));
    }

    @Test
    public void testNotifyPriceDropStatus_DestroyedTabRemovesFromServiceAndPrefs() {
        MockTab tab = createTab(20);
        mService.notifyPriceDropStatus(tab, true);
        assertTrue(mService.getTabsWithPriceDropForTesting().contains(tab));

        tab.destroy();
        mService.notifyPriceDropStatus(tab, true);

        assertFalse(mService.getTabsWithPriceDropForTesting().contains(tab));
        assertFalse(mService.getPersistedTabIdsWithPriceDrop().contains(tab.getId()));
    }

    @Test
    public void testNotifyPriceDropStatus_TabDestroyedWhileClosing() {
        MockTab tab = createTab(123);
        mService.notifyPriceDropStatus(tab, true);
        assertTrue(mService.getTabsWithPriceDropForTesting().contains(tab));
        assertTrue(mService.getPersistedTabIdsWithPriceDrop().contains(tab.getId()));

        tab.setClosing(true);
        tab.destroy();

        assertFalse(mService.getTabsWithPriceDropForTesting().contains(tab));
        assertFalse(mService.getPersistedTabIdsWithPriceDrop().contains(tab.getId()));
    }

    @Test
    public void testNotifyPriceDropStatus_TabDestroyedWithoutClosing() {
        MockTab tab = createTab(456);
        mService.notifyPriceDropStatus(tab, true);
        assertTrue(mService.getTabsWithPriceDropForTesting().contains(tab));

        tab.destroy();

        assertFalse(mService.getTabsWithPriceDropForTesting().contains(tab));
        assertTrue(mService.getPersistedTabIdsWithPriceDrop().contains(tab.getId()));
    }

    @Test
    public void testInitialize_FiltersDestroyedAndCleansUpOnDestroy() {
        MockTab destroyedTab = createTab(1);
        destroyedTab.destroy();
        MockTab liveTab = createTab(2);

        Set<Tab> tabs = new HashSet<>(Arrays.asList(destroyedTab, liveTab));
        mService.initialize(tabs);

        assertEquals(
                new HashSet<>(Arrays.asList(liveTab)), mService.getTabsWithPriceDropForTesting());

        liveTab.destroy();
        assertTrue(mService.getTabsWithPriceDropForTesting().isEmpty());
    }

    @Test
    public void testNotifyPriceDropStatus_FalseRemovesObserver() {
        MockTab tab = createTab(789);
        Set<TabObserver> initialObservers = new HashSet<>(tab.getObservers());

        mService.notifyPriceDropStatus(tab, true);
        TabObserver observer = getAddedObserver(tab, initialObservers);
        assertTrue(tab.hasObserverForTesting(observer));
        assertTrue(mService.getTabsWithPriceDropForTesting().contains(tab));
        assertTrue(mService.getPersistedTabIdsWithPriceDrop().contains(tab.getId()));

        mService.notifyPriceDropStatus(tab, false);
        assertFalse(tab.hasObserverForTesting(observer));
        assertFalse(mService.getTabsWithPriceDropForTesting().contains(tab));
        assertFalse(mService.getPersistedTabIdsWithPriceDrop().contains(tab.getId()));
    }

    @Test
    public void testProfileDestroyedClearsTabsAndObservers() {
        ShoppingPersistedTabDataService service =
                ShoppingPersistedTabDataService.getForProfile(mProfile);
        MockTab tab = createTab(321);
        Set<TabObserver> initialObservers = new HashSet<>(tab.getObservers());

        service.notifyPriceDropStatus(tab, true);
        TabObserver observer = getAddedObserver(tab, initialObservers);
        assertTrue(tab.hasObserverForTesting(observer));
        assertTrue(service.getTabsWithPriceDropForTesting().contains(tab));

        ProfileManager.onProfileDestroyed(mProfile);

        assertTrue(service.getTabsWithPriceDropForTesting().isEmpty());
        assertFalse(tab.hasObserverForTesting(observer));
    }

    @Test
    public void testDetachmentKeepsObserverUntilDestroyed() {
        MockTab tab = createTab(654);
        Set<TabObserver> initialObservers = new HashSet<>(tab.getObservers());
        mService.notifyPriceDropStatus(tab, true);
        TabObserver observer = getAddedObserver(tab, initialObservers);

        tab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        assertTrue(tab.hasObserverForTesting(observer));
        assertTrue(mService.getTabsWithPriceDropForTesting().contains(tab));

        tab.destroy();
        assertFalse(tab.hasObserverForTesting(observer));
        assertFalse(mService.getTabsWithPriceDropForTesting().contains(tab));
    }

    @Test
    public void testDestroyBeforeInitialize_DoesNotInvokeCallbackOrAssert() {
        MockTab liveTab = createTab(987);
        int initialObserverCount = liveTab.getObservers().size();
        mService.destroy();

        mService.initialize(new HashSet<>(Arrays.asList(liveTab)));
        assertFalse(mService.isInitialized());
        assertEquals(initialObserverCount, liveTab.getObservers().size());

        mService.notifyPriceDropStatus(liveTab, true);
        assertFalse(mService.isInitialized());
        assertTrue(mService.getTabsWithPriceDropForTesting().isEmpty());
        assertEquals(initialObserverCount, liveTab.getObservers().size());
        assertEquals("", mPrefService.getString(Pref.PRICE_TRACKING_TAB_IDS_WITH_PRICE_DROP));

        AtomicBoolean called = new AtomicBoolean();
        mService.getAllShoppingPersistedTabDataWithPriceDrop(items -> called.set(true));
        assertFalse(called.get());
        assertTrue(mService.getPersistedTabIdsWithPriceDrop().isEmpty());
    }

    @Test
    public void testPersistedTabIds_StoredAsJsonArray() {
        mService.notifyPriceDropStatus(createTab(34), true);
        mService.notifyPriceDropStatus(createTab(12), true);
        mService.notifyPriceDropStatus(createTab(12), true);
        assertEquals(
                "[12,34]", mPrefService.getString(Pref.PRICE_TRACKING_TAB_IDS_WITH_PRICE_DROP));

        mPrefService.setString(Pref.PRICE_TRACKING_TAB_IDS_WITH_PRICE_DROP, "[56,78]");
        assertEquals(
                new HashSet<>(Arrays.asList(56, 78)), mService.getPersistedTabIdsWithPriceDrop());
    }

    @Test
    public void testPersistedTabIds_PerProfile() {
        when(mOffTheRecordProfile.getOriginalProfile()).thenReturn(mProfile);
        mService.notifyPriceDropStatus(createTab(1), true);

        ShoppingPersistedTabDataService anotherService =
                new ShoppingPersistedTabDataService(mAnotherProfile);
        assertTrue(anotherService.getPersistedTabIdsWithPriceDrop().isEmpty());
        anotherService.destroy();

        // Off-the-record profiles use their original profile's tab IDs.
        ShoppingPersistedTabDataService offTheRecordService =
                new ShoppingPersistedTabDataService(mOffTheRecordProfile);
        assertEquals(
                new HashSet<>(Collections.singletonList(1)),
                offTheRecordService.getPersistedTabIdsWithPriceDrop());
        offTheRecordService.destroy();
    }

    @Test
    public void testGetPersistedTabIds_InvalidPrefIsEmpty() {
        mPrefService.setString(Pref.PRICE_TRACKING_TAB_IDS_WITH_PRICE_DROP, "not json");
        assertTrue(mService.getPersistedTabIdsWithPriceDrop().isEmpty());
    }

    private MockTab createTab(int id) {
        return new MockTab(id, mProfile);
    }

    private static TabObserver getAddedObserver(MockTab tab, Set<TabObserver> initialObservers) {
        for (TabObserver observer : tab.getObservers()) {
            if (!initialObservers.contains(observer)) {
                return observer;
            }
        }
        throw new AssertionError("Expected a new TabObserver to be registered.");
    }
}
