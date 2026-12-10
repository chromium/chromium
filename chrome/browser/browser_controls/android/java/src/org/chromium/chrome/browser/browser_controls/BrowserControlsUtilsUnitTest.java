// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browser_controls;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.doReturn;

import android.content.Context;
import android.content.res.Configuration;
import android.content.res.Resources;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.display.DisplayAndroid;

/** Unit tests for {@link BrowserControlsUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BrowserControlsUtilsUnitTest {
    private static final String HISTOGRAM_AVAILABLE_WINDOW_HEIGHT =
            "Android.BrowserControls.AvailableWindowHeight";
    private static final String HISTOGRAM_PERCENTAGE_MAX_HEIGHT =
            "Android.BrowserControls.PercentageOfWindowUsedByBrowserControlsAtMaxHeight";
    private static final String HISTOGRAM_PERCENTAGE_MIN_HEIGHT =
            "Android.BrowserControls.PercentageOfWindowUsedByBrowserControlsAtMinHeight";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BrowserControlsStateProvider mStateProvider;
    @Mock private Context mContext;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private Resources mResources;
    @Mock private DisplayAndroid mDisplayAndroid;

    private final Configuration mConfig = new Configuration();

    @Before
    public void setUp() {
        doReturn(mResources).when(mContext).getResources();
        doReturn(mConfig).when(mResources).getConfiguration();
        doReturn(mDisplayAndroid).when(mWindowAndroid).getDisplay();
        doReturn(1.0f).when(mDisplayAndroid).getDipScale();
        mConfig.screenHeightDp = 800;
    }

    @Test
    public void testGetWindowHeight() {
        assertEquals(800, BrowserControlsUtils.getWindowHeight(mContext, mWindowAndroid));

        doReturn(2.0f).when(mDisplayAndroid).getDipScale();
        assertEquals(1600, BrowserControlsUtils.getWindowHeight(mContext, mWindowAndroid));

        doReturn(2.5f).when(mDisplayAndroid).getDipScale();
        assertEquals(2000, BrowserControlsUtils.getWindowHeight(mContext, mWindowAndroid));

        mConfig.screenHeightDp = 1000;
        doReturn(2.0f).when(mDisplayAndroid).getDipScale();
        assertEquals(2000, BrowserControlsUtils.getWindowHeight(mContext, mWindowAndroid));
    }

    @Test
    public void testCalculatePercentageOfWindowUsed() {
        assertEquals(25, BrowserControlsUtils.calculatePercentageOfWindowUsed(50, 200));
        assertEquals(33, BrowserControlsUtils.calculatePercentageOfWindowUsed(1, 3));
        assertEquals(67, BrowserControlsUtils.calculatePercentageOfWindowUsed(2, 3));
        assertEquals(0, BrowserControlsUtils.calculatePercentageOfWindowUsed(0, 200));

        // 0 or negative window height returns 0.
        assertEquals(0, BrowserControlsUtils.calculatePercentageOfWindowUsed(50, 0));
        assertEquals(0, BrowserControlsUtils.calculatePercentageOfWindowUsed(50, -100));

        // Negative controls height returns 0.
        assertEquals(0, BrowserControlsUtils.calculatePercentageOfWindowUsed(-10, 200));

        // Clamped at 100.
        assertEquals(100, BrowserControlsUtils.calculatePercentageOfWindowUsed(250, 200));
    }

    @Test
    public void testRecordCombinedControlsMetrics() {
        doReturn(100).when(mStateProvider).getTopControlsHeight();
        doReturn(60).when(mStateProvider).getBottomControlsHeight();
        doReturn(0).when(mStateProvider).getTopControlsMinHeight();
        doReturn(20).when(mStateProvider).getBottomControlsMinHeight();

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(HISTOGRAM_AVAILABLE_WINDOW_HEIGHT, 800)
                        .expectIntRecord(HISTOGRAM_PERCENTAGE_MAX_HEIGHT, 20)
                        .expectIntRecord(HISTOGRAM_PERCENTAGE_MIN_HEIGHT, 3)
                        .build();

        BrowserControlsUtils.recordCombinedControlsMetrics(
                mStateProvider, mContext, mWindowAndroid);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testRecordCombinedControlsMetrics_ZeroOrNegativeWindowHeight() {
        mConfig.screenHeightDp = 0;
        doReturn(100).when(mStateProvider).getTopControlsHeight();
        doReturn(50).when(mStateProvider).getBottomControlsHeight();

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(HISTOGRAM_AVAILABLE_WINDOW_HEIGHT)
                        .expectNoRecords(HISTOGRAM_PERCENTAGE_MAX_HEIGHT)
                        .expectNoRecords(HISTOGRAM_PERCENTAGE_MIN_HEIGHT)
                        .build();

        BrowserControlsUtils.recordCombinedControlsMetrics(
                mStateProvider, mContext, mWindowAndroid);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testRecordCombinedControlsMetrics_ClampedAt100Percent() {
        doReturn(500).when(mStateProvider).getTopControlsHeight();
        doReturn(500).when(mStateProvider).getBottomControlsHeight();
        doReturn(450).when(mStateProvider).getTopControlsMinHeight();
        doReturn(450).when(mStateProvider).getBottomControlsMinHeight();

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(HISTOGRAM_AVAILABLE_WINDOW_HEIGHT, 800)
                        .expectIntRecord(HISTOGRAM_PERCENTAGE_MAX_HEIGHT, 100)
                        .expectIntRecord(HISTOGRAM_PERCENTAGE_MIN_HEIGHT, 100)
                        .build();

        BrowserControlsUtils.recordCombinedControlsMetrics(
                mStateProvider, mContext, mWindowAndroid);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testIsToolbarScrolledOffScreen_TopZeroMinHeight() {
        stubTop(/* height= */ 56, /* minHeight= */ 0, /* minHeightOffset= */ 0, /* offset= */ -56);
        assertTrue(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        stubTop(/* height= */ 56, /* minHeight= */ 0, /* minHeightOffset= */ 0, /* offset= */ -55);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        stubTop(/* height= */ 56, /* minHeight= */ 0, /* minHeightOffset= */ 0, /* offset= */ 0);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        // No top controls.
        stubTop(/* height= */ 0, /* minHeight= */ 0, /* minHeightOffset= */ 0, /* offset= */ 0);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        // A height-shrink animation can move the top controls below their resting position.
        stubTop(/* height= */ 56, /* minHeight= */ 0, /* minHeightOffset= */ 0, /* offset= */ 56);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));
    }

    @Test
    public void testIsToolbarScrolledOffScreen_TopNonScrollableStrip() {
        stubTop(
                /* height= */ 80,
                /* minHeight= */ 24,
                /* minHeightOffset= */ 24,
                /* offset= */ -56);
        assertTrue(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        stubTop(
                /* height= */ 80,
                /* minHeight= */ 24,
                /* minHeightOffset= */ 24,
                /* offset= */ -60);
        assertTrue(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        stubTop(
                /* height= */ 80,
                /* minHeight= */ 24,
                /* minHeightOffset= */ 24,
                /* offset= */ -55);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        stubTop(/* height= */ 80, /* minHeight= */ 24, /* minHeightOffset= */ 24, /* offset= */ 0);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));
    }

    @Test
    public void testIsToolbarScrolledOffScreen_TopPinnedToolbar() {
        stubTop(/* height= */ 80, /* minHeight= */ 80, /* minHeightOffset= */ 80, /* offset= */ 0);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        stubTop(
                /* height= */ 80,
                /* minHeight= */ 100,
                /* minHeightOffset= */ 100,
                /* offset= */ 0);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));
    }

    @Test
    public void testIsToolbarScrolledOffScreen_TopMinHeightAnimating() {
        // The min height grows from 0 to 24 px, and the toolbar moves down with the strip.
        stubTop(
                /* height= */ 80,
                /* minHeight= */ 24,
                /* minHeightOffset= */ 10,
                /* offset= */ -70);
        assertTrue(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        stubTop(
                /* height= */ 80,
                /* minHeight= */ 24,
                /* minHeightOffset= */ 10,
                /* offset= */ -60);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        // The min height shrinks from 40 to 24 px.
        stubTop(
                /* height= */ 80,
                /* minHeight= */ 24,
                /* minHeightOffset= */ 40,
                /* offset= */ -56);
        assertTrue(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        stubTop(
                /* height= */ 80,
                /* minHeight= */ 24,
                /* minHeightOffset= */ 40,
                /* offset= */ -40);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        // A stale min height offset of 0 px leaves 24 px of the toolbar visible.
        stubTop(/* height= */ 80, /* minHeight= */ 24, /* minHeightOffset= */ 0, /* offset= */ -56);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));
    }

    @Test
    public void testIsToolbarScrolledOffScreen_BottomZeroMinHeight() {
        stubBottom(
                /* height= */ 56, /* minHeight= */ 0, /* minHeightOffset= */ 0, /* offset= */ 56);
        assertTrue(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        stubBottom(
                /* height= */ 56, /* minHeight= */ 0, /* minHeightOffset= */ 0, /* offset= */ 55);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        stubBottom(/* height= */ 56, /* minHeight= */ 0, /* minHeightOffset= */ 0, /* offset= */ 0);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        // No bottom controls.
        stubBottom(/* height= */ 0, /* minHeight= */ 0, /* minHeightOffset= */ 0, /* offset= */ 0);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        // A height-shrink animation can produce a negative bottom offset.
        stubBottom(
                /* height= */ 56, /* minHeight= */ 0, /* minHeightOffset= */ 0, /* offset= */ -20);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));
    }

    @Test
    public void testIsToolbarScrolledOffScreen_BottomNonScrollableChin() {
        // Toolbar (56 px) + NEVER_SCROLL_OFF bottom chin (24 px): hiddenRatio is 0.7 (< 1.0).
        stubBottom(
                /* height= */ 80, /* minHeight= */ 24, /* minHeightOffset= */ 24, /* offset= */ 56);
        assertTrue(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        // Over-scrolled past height - visibleMinHeight.
        stubBottom(
                /* height= */ 80, /* minHeight= */ 24, /* minHeightOffset= */ 24, /* offset= */ 60);
        assertTrue(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        // 1 px of the toolbar is still visible above the chin.
        stubBottom(
                /* height= */ 80, /* minHeight= */ 24, /* minHeightOffset= */ 24, /* offset= */ 55);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        stubBottom(
                /* height= */ 80, /* minHeight= */ 24, /* minHeightOffset= */ 24, /* offset= */ 0);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));
    }

    @Test
    public void testIsToolbarScrolledOffScreen_BottomPinnedToolbar() {
        // NEVER_SCROLL_OFF Read Aloud mini player (72 px) above 56 px toolbar pins all layers.
        stubBottom(
                /* height= */ 128,
                /* minHeight= */ 128,
                /* minHeightOffset= */ 128,
                /* offset= */ 0);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        // First cc frame of the Read Aloud SHOWING animation: ratio stays 0 (offset == 128) and
        // minHeightOffset starts at 56, so offset >= height - visibleMinHeight (128 >= 72) would
        // evaluate true without the height <= minHeight guard.
        stubBottom(
                /* height= */ 128,
                /* minHeight= */ 128,
                /* minHeightOffset= */ 56,
                /* offset= */ 128);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        // height < minHeight.
        stubBottom(
                /* height= */ 80,
                /* minHeight= */ 100,
                /* minHeightOffset= */ 100,
                /* offset= */ 0);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));
    }

    @Test
    public void testIsToolbarScrolledOffScreen_BottomMinHeightAnimating() {
        // The min height grows from 0 to 24 px, and the toolbar moves up with the chin.
        stubBottom(
                /* height= */ 80, /* minHeight= */ 24, /* minHeightOffset= */ 10, /* offset= */ 70);
        assertTrue(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        stubBottom(
                /* height= */ 80, /* minHeight= */ 24, /* minHeightOffset= */ 10, /* offset= */ 60);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        // The min height shrinks from 40 to 24 px.
        stubBottom(
                /* height= */ 80, /* minHeight= */ 24, /* minHeightOffset= */ 40, /* offset= */ 56);
        assertTrue(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        stubBottom(
                /* height= */ 80, /* minHeight= */ 24, /* minHeightOffset= */ 40, /* offset= */ 40);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        // A stale min height offset of 0 px leaves 24 px of the toolbar visible.
        stubBottom(
                /* height= */ 80, /* minHeight= */ 24, /* minHeightOffset= */ 0, /* offset= */ 56);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));
    }

    @Test
    public void testIsToolbarScrolledOffScreen_PositionIsolationAndInvalidPosition() {
        // BOTTOM position ignores scrolled-off top controls when bottom controls are visible.
        stubTop(/* height= */ 56, /* minHeight= */ 0, /* minHeightOffset= */ 0, /* offset= */ -56);
        stubBottom(/* height= */ 56, /* minHeight= */ 0, /* minHeightOffset= */ 0, /* offset= */ 0);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        // TOP position ignores scrolled-off bottom controls when top controls are visible.
        stubBottom(
                /* height= */ 56, /* minHeight= */ 0, /* minHeightOffset= */ 0, /* offset= */ 56);
        stubTop(/* height= */ 56, /* minHeight= */ 0, /* minHeightOffset= */ 0, /* offset= */ 0);
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));

        // Unknown controls position always returns false even if both offsets look scrolled off.
        stubTop(/* height= */ 56, /* minHeight= */ 0, /* minHeightOffset= */ 0, /* offset= */ -56);
        stubBottom(
                /* height= */ 56, /* minHeight= */ 0, /* minHeightOffset= */ 0, /* offset= */ 56);
        doReturn(ControlsPosition.NUM_ENTRIES).when(mStateProvider).getControlsPosition();
        assertFalse(BrowserControlsUtils.isToolbarScrolledOffScreen(mStateProvider));
    }

    private void stubTop(int height, int minHeight, int minHeightOffset, int offset) {
        doReturn(ControlsPosition.TOP).when(mStateProvider).getControlsPosition();
        doReturn(height).when(mStateProvider).getTopControlsHeight();
        doReturn(minHeight).when(mStateProvider).getTopControlsMinHeight();
        doReturn(minHeightOffset).when(mStateProvider).getTopControlsMinHeightOffset();
        doReturn(offset).when(mStateProvider).getTopControlOffset();
    }

    private void stubBottom(int height, int minHeight, int minHeightOffset, int offset) {
        doReturn(ControlsPosition.BOTTOM).when(mStateProvider).getControlsPosition();
        doReturn(height).when(mStateProvider).getBottomControlsHeight();
        doReturn(minHeight).when(mStateProvider).getBottomControlsMinHeight();
        doReturn(minHeightOffset).when(mStateProvider).getBottomControlsMinHeightOffset();
        doReturn(offset).when(mStateProvider).getBottomControlOffset();
    }
}
