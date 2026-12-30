// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static android.view.KeyEvent.KEYCODE_PAGE_DOWN;
import static android.view.KeyEvent.KEYCODE_PAGE_UP;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;

import android.view.KeyEvent;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** Unit tests for {@link TabKeyEventHandler}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabKeyEventHandlerUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Profile mProfile;

    private MockTabModel mTabModel;
    private final Map<TabGroupId, List<Tab>> mTabGroups = new HashMap<>();
    private int mNextTabId = 2748;

    @Before
    public void setUp() {
        mTabModel =
                spy(
                        new MockTabModel(mProfile, /* delegate= */ null) {
                            @Override
                            public List<Tab> getTabsInGroup(@Nullable TabGroupId tabGroupId) {
                                return mTabGroups.getOrDefault(tabGroupId, List.of());
                            }
                        });
    }

    @Test
    public void testMoveForwardSingleTab() {
        addTab();
        Tab tab1 = addTab();

        TabKeyEventHandler.onPageKeyEvent(
                new TabKeyEventData(tab1.getId(), KEYCODE_PAGE_UP),
                mTabModel,
                /* moveSingleTab= */ true);

        verify(mTabModel).moveTab(tab1.getId(), 0);
    }

    @Test
    public void testMoveBackwardSingleTab() {
        Tab tab0 = addTab();
        addTab();

        TabKeyEventHandler.onPageKeyEvent(
                new TabKeyEventData(tab0.getId(), KEYCODE_PAGE_DOWN),
                mTabModel,
                /* moveSingleTab= */ true);

        verify(mTabModel).moveTab(tab0.getId(), 1);
    }

    @Test
    public void testMoveForwardGroupedTabOutOfGroup() {
        addTab();
        List<Tab> group = addTabGroup();
        Tab tab1 = group.get(0);

        TabKeyEventHandler.onPageKeyEvent(
                new TabKeyEventData(tab1.getId(), KEYCODE_PAGE_UP),
                mTabModel,
                /* moveSingleTab= */ true);

        verify(mTabModel, never()).moveTab(anyInt(), anyInt());
    }

    @Test
    public void testMoveBackwardGroupTabOutOfGroup() {
        List<Tab> group = addTabGroup();
        Tab tab1 = group.get(1);
        addTab();

        TabKeyEventHandler.onPageKeyEvent(
                new TabKeyEventData(tab1.getId(), KEYCODE_PAGE_DOWN),
                mTabModel,
                /* moveSingleTab= */ true);

        verify(mTabModel, never()).moveTab(anyInt(), anyInt());
    }

    @Test
    public void testMoveBackwardSingleTabWithGroup() {
        Tab tab = addTab();
        addTabGroup();

        TabKeyEventHandler.onPageKeyEvent(
                new TabKeyEventData(tab.getId(), KEYCODE_PAGE_DOWN),
                mTabModel,
                /* moveSingleTab= */ false);

        verify(mTabModel).moveTab(tab.getId(), 2);
    }

    @Test
    public void testMoveForwardGroupWithGroup() {
        addTabGroup();
        Tab tab = addTab();

        TabKeyEventHandler.onPageKeyEvent(
                new TabKeyEventData(tab.getId(), KEYCODE_PAGE_UP),
                mTabModel,
                /* moveSingleTab= */ false);

        verify(mTabModel).moveTab(tab.getId(), 0);
    }

    @Test
    public void testMoveBackwardGroupedTab() {
        List<Tab> group = addTabGroup();
        Tab tab = group.get(0);
        addTab();

        TabKeyEventHandler.onPageKeyEvent(
                new TabKeyEventData(tab.getId(), KEYCODE_PAGE_DOWN),
                mTabModel,
                /* moveSingleTab= */ false);

        verify(mTabModel).moveGroupToIndex(tab.getTabGroupId(), 2);
    }

    @Test
    public void testReorderTab_MoveForward() {
        addTab();
        Tab tab1 = addTab();

        TabKeyEventHandler.reorderTab(
                mTabModel, tab1.getId(), /* toPrevious= */ true, /* moveSingleTab= */ true);

        verify(mTabModel).moveTab(tab1.getId(), 0);
    }

    @Test
    public void testReorderTab_MoveBackward() {
        Tab tab0 = addTab();
        addTab();

        TabKeyEventHandler.reorderTab(
                mTabModel, tab0.getId(), /* toPrevious= */ false, /* moveSingleTab= */ true);

        verify(mTabModel).moveTab(tab0.getId(), 1);
    }

    @Test
    public void testIsCtrlDpadReorderEvent() {
        KeyEvent ctrlUp =
                new KeyEvent(
                        0,
                        0,
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_DPAD_UP,
                        0,
                        KeyEvent.META_CTRL_ON);
        KeyEvent ctrlDown =
                new KeyEvent(
                        0,
                        0,
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_DPAD_DOWN,
                        0,
                        KeyEvent.META_CTRL_ON);
        KeyEvent nonCtrlUp =
                new KeyEvent(0, 0, KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DPAD_UP, 0, 0);
        KeyEvent ctrlPageUp =
                new KeyEvent(
                        0,
                        0,
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_PAGE_UP,
                        0,
                        KeyEvent.META_CTRL_ON);

        assertTrue(TabKeyEventHandler.isCtrlDpadReorderEvent(ctrlUp));
        assertTrue(TabKeyEventHandler.isCtrlDpadReorderEvent(ctrlDown));
        assertFalse(TabKeyEventHandler.isCtrlDpadReorderEvent(nonCtrlUp));
        assertFalse(TabKeyEventHandler.isCtrlDpadReorderEvent(ctrlPageUp));
    }

    @Test
    public void testIsMovePrevious() {
        KeyEvent dpadUp = new KeyEvent(0, 0, KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DPAD_UP, 0, 0);
        KeyEvent dpadDown =
                new KeyEvent(0, 0, KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DPAD_DOWN, 0, 0);

        assertTrue(TabKeyEventHandler.isMovePrevious(dpadUp));
        assertFalse(TabKeyEventHandler.isMovePrevious(dpadDown));
    }

    private Tab addTab() {
        return mTabModel.addTab(mNextTabId++);
    }

    private List<Tab> addTabGroup() {
        Tab tab0 = addTab();
        Tab tab1 = addTab();

        TabGroupId tabGroupId = TabGroupId.generateNew();
        tab0.setTabGroupId(tabGroupId);
        tab1.setTabGroupId(tabGroupId);

        List<Tab> tabs = List.of(tab0, tab1);
        mTabGroups.put(tabGroupId, tabs);
        return tabs;
    }
}
