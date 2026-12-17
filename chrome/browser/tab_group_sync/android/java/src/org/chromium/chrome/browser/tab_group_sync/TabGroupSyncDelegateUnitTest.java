// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_group_sync;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.verify;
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
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncDelegate.Deps;
import org.chromium.chrome.browser.tabwindow.ProfileTabWindowLookup;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;

import java.util.List;

/** Unit tests for the {@link TabGroupSyncDelegate}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabGroupSyncDelegateUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Profile mProfile;
    @Mock private TabWindowManager mTabWindowManager;
    @Mock private ProfileTabWindowLookup mProfileTabWindowLookup;

    private TabGroupSyncDelegate mDelegate;

    @Before
    public void setUp() {
        when(mTabWindowManager.forProfile(mProfile)).thenReturn(mProfileTabWindowLookup);
        TabGroupSyncDelegate.Deps deps = new Deps(mTabWindowManager);
        mDelegate = TabGroupSyncDelegate.create(mProfile, deps);
        verify(mTabWindowManager).addObserver(eq(mDelegate));
    }

    @After
    public void tearDown() {
        mDelegate.destroy();
        verify(mTabWindowManager).removeObserver(eq(mDelegate));
    }

    @Test
    public void testBasic() {}

    @Test
    public void testGetSelectedTabs_empty() {
        assertArrayEquals(new int[0], mDelegate.getSelectedTabs());
    }

    @Test
    public void testGetSelectedTabs_multipleWindows() {
        MockTabModel model1 = createTabModel(1);
        MockTabModel model2 = createTabModel(2);
        when(mProfileTabWindowLookup.getAllTabModels()).thenReturn(List.of(model1, model2));

        assertArrayEquals(new int[] {1, 2}, mDelegate.getSelectedTabs());
    }

    @Test
    public void testGetSelectedTabs_invalidTabIdFiltered() {
        MockTabModel model1 = createTabModel(Tab.INVALID_TAB_ID);
        MockTabModel model2 = createTabModel(2);
        when(mProfileTabWindowLookup.getAllTabModels()).thenReturn(List.of(model1, model2));

        assertArrayEquals(new int[] {2}, mDelegate.getSelectedTabs());
    }

    @Test
    public void testGetTabTitle() {
        MockTabModel model1 = createTabModel(1, "First");
        MockTabModel model2 = createTabModel(2, "Second");
        when(mProfileTabWindowLookup.getAllTabModels()).thenReturn(List.of(model1, model2));

        assertEquals("Second", mDelegate.getTabTitle(2));
        assertEquals("", mDelegate.getTabTitle(99));
    }

    private MockTabModel createTabModel(@TabId int selectedTabId) {
        return createTabModel(selectedTabId, "");
    }

    private MockTabModel createTabModel(@TabId int selectedTabId, String title) {
        MockTabModel model = new MockTabModel(mProfile, null);
        if (selectedTabId != Tab.INVALID_TAB_ID) {
            MockTab tab = model.addTab(selectedTabId);
            tab.setTitle(title);
            model.setIndex(0, TabSelectionType.FROM_USER);
        }
        return model;
    }
}
