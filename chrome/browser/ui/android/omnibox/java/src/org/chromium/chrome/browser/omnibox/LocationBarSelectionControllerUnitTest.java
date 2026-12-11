// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.view.KeyEvent;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.omnibox.LocationBarSelectionController.SelectableView;
import org.chromium.chrome.browser.omnibox.suggestions.SelectionController.TraversalMode;

import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;

/** Robolectric unit tests for {@link LocationBarSelectionController}. */
@RunWith(BaseRobolectricTestRunner.class)
public class LocationBarSelectionControllerUnitTest {
    private static class TestSelectableView implements SelectableView {
        private final boolean mIsAutocompleteList;
        private boolean mVisible;
        private boolean mSelected;

        TestSelectableView(boolean visible, boolean isAutocompleteList) {
            mVisible = visible;
            mIsAutocompleteList = isAutocompleteList;
        }

        void setVisible(boolean visible) {
            mVisible = visible;
        }

        boolean isSelected() {
            return mSelected;
        }

        @Override
        public boolean isAutocompleteList() {
            return mIsAutocompleteList;
        }

        @Override
        public boolean isVisible() {
            return mVisible;
        }

        @Override
        public void setSelected(boolean isSelected) {
            mSelected = isSelected;
        }

        @Override
        public void handleActivationEvent(KeyEvent event) {}
    }

    private TestSelectableView mUrlBar;
    private TestSelectableView mActivationChip;
    private TestSelectableView mAutocompleteList;
    private TestSelectableView mTrailingButton;
    private LocationBarSelectionController mController;

    @Before
    public void setUp() {
        mUrlBar = new TestSelectableView(/* visible= */ true, /* isAutocompleteList= */ false);
        mActivationChip =
                new TestSelectableView(/* visible= */ false, /* isAutocompleteList= */ false);
        mAutocompleteList =
                new TestSelectableView(/* visible= */ true, /* isAutocompleteList= */ true);
        mTrailingButton =
                new TestSelectableView(/* visible= */ true, /* isAutocompleteList= */ false);
        mController =
                new LocationBarSelectionController(
                        List.of(mUrlBar, mActivationChip, mAutocompleteList, mTrailingButton));
    }

    @Test
    public void testSelectNextAndPrevious_skipsInvisibleViews() {
        assertSame(mUrlBar, mController.getSelectedView());
        assertTrue(mUrlBar.isSelected());

        assertTrue(mController.selectNextItem());
        assertSame(mAutocompleteList, mController.getSelectedView());
        assertFalse(mUrlBar.isSelected());
        assertTrue(mAutocompleteList.isSelected());

        assertTrue(mController.selectPreviousItem());
        assertSame(mUrlBar, mController.getSelectedView());
        assertTrue(mUrlBar.isSelected());
        assertFalse(mAutocompleteList.isSelected());
    }

    @Test
    public void testSaturatingMode_stopsAtBoundariesWithInvisibleEndpoints() {
        mTrailingButton.setVisible(false);
        assertFalse(mController.selectPreviousItem());
        assertSame(mUrlBar, mController.getSelectedView());

        assertTrue(mController.selectNextItem());
        assertSame(mAutocompleteList, mController.getSelectedView());
        assertFalse(mController.selectNextItem());
        assertSame(mAutocompleteList, mController.getSelectedView());
    }

    @Test
    public void testAutocompleteRemainsSelected_whenEarlierViewBecomesVisible() {
        assertTrue(mController.selectNextItem());
        assertSame(mAutocompleteList, mController.getSelectedView());
        assertTrue(mController.isAutocompleteListSelected());

        // Making an earlier view visible must not shift selection away from the autocomplete list.
        mActivationChip.setVisible(true);
        assertSame(mAutocompleteList, mController.getSelectedView());
        assertTrue(mController.isAutocompleteListSelected());

        // Forward traversal should move to the trailing button, not re-enter the autocomplete list.
        assertTrue(mController.selectNextItem());
        assertSame(mTrailingButton, mController.getSelectedView());
    }

    @Test
    public void testAutocompleteRemainsSelected_whenEarlierViewBecomesInvisible() {
        mActivationChip.setVisible(true);
        assertTrue(mController.selectAutocompleteList());
        assertSame(mAutocompleteList, mController.getSelectedView());

        mActivationChip.setVisible(false);
        assertSame(mAutocompleteList, mController.getSelectedView());
        assertTrue(mController.isAutocompleteListSelected());

        assertTrue(mController.selectNextItem());
        assertSame(mTrailingButton, mController.getSelectedView());
    }

    @Test
    public void testSelectAutocompleteList_returnsFalseWhenInvisible() {
        mAutocompleteList.setVisible(false);
        assertFalse(mController.selectAutocompleteList());
        assertSame(mUrlBar, mController.getSelectedView());
    }

    @Test
    public void testIsAutocompleteListSelected_falseWhenAutocompleteBecomesInvisible() {
        assertTrue(mController.selectAutocompleteList());
        assertTrue(mController.isAutocompleteListSelected());

        mAutocompleteList.setVisible(false);
        assertFalse(mController.isAutocompleteListSelected());

        assertTrue(mController.selectNextItem());
        assertSame(mTrailingButton, mController.getSelectedView());
    }

    @Test
    public void testWrappingMode_wrapsSkippingInvisibleViews() {
        mController.setSelectionMode(TraversalMode.WRAPPING);
        mTrailingButton.setVisible(false);

        assertTrue(mController.selectNextItem());
        assertSame(mAutocompleteList, mController.getSelectedView());
        assertTrue(mController.selectNextItem());
        assertSame(mUrlBar, mController.getSelectedView());
        assertTrue(mController.selectPreviousItem());
        assertSame(mAutocompleteList, mController.getSelectedView());
    }

    @Test
    public void testReset_whenFirstViewInvisible_selectsFirstVisibleView() {
        AtomicInteger callbackCount = new AtomicInteger();
        mController.setSelectionChangedCallback(callbackCount::incrementAndGet);
        callbackCount.set(0);

        mUrlBar.setVisible(false);
        mActivationChip.setVisible(true);
        mController.reset();

        assertSame(mActivationChip, mController.getSelectedView());
        assertTrue(mActivationChip.isSelected());
        assertEquals(Integer.valueOf(1), mController.getPosition());
        assertEquals(1, callbackCount.get());
    }

    @Test
    public void testReset_inSentinelMode_parksAtSentinel() {
        mController.setSelectionMode(TraversalMode.SATURATING_WITH_SENTINEL);
        mController.reset();

        assertTrue(mController.isParkedAtSentinel());
        assertNull(mController.getPosition());
    }

    @Test
    public void testSelectionChangedCallback_notInvokedOnFailedTransitions() {
        AtomicInteger callbackCount = new AtomicInteger();
        mController.setSelectionChangedCallback(callbackCount::incrementAndGet);
        assertEquals(1, callbackCount.get());
        callbackCount.set(0);

        mAutocompleteList.setVisible(false);
        assertFalse(mController.selectPreviousItem());
        assertFalse(mController.selectAutocompleteList());
        assertEquals(0, callbackCount.get());
    }
}
