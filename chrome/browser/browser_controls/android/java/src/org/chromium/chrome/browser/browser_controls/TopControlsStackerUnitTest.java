// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browser_controls;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.anyBoolean;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import android.content.Context;
import android.content.res.Configuration;
import android.content.res.Resources;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker.ScrollBehavior;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker.TopControlType;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker.TopControlVisibility;
import org.chromium.components.browser_ui.util.BrowserControlsVisibilityDelegate;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.display.DisplayAndroid;

/** Unit tests for {@link TopControlsStacker}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TopControlsStackerUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    private static final int OFFSET_NOT_OBSERVED = -1024;
    private static final String HISTOGRAM_NUMBER_OF_VISIBLE_LAYERS =
            "Android.TopControlsStacker.NumberOfVisibleLayers";
    private static final String HISTOGRAM_PERCENTAGE_MAX_HEIGHT =
            "Android.TopControlsStacker.PercentageOfWindowUsedByTopControlsAtMaxHeight";
    private static final String HISTOGRAM_PERCENTAGE_MIN_HEIGHT =
            "Android.TopControlsStacker.PercentageOfWindowUsedByTopControlsAtMinHeight";

    /** Mock implementation of TestLayer for testing purposes. */
    private static class TestLayer implements TopControlLayer {
        private static final int LAYER_HEIGHT_STATUS_INDICATOR = 20;
        private static final int LAYER_HEIGHT_TAB_STRIP = 50;
        private static final int LAYER_HEIGHT_TOOLBAR = 100;
        private static final int LAYER_HEIGHT_BOOKMARK_BAR = 120;
        private static final int LAYER_HEIGHT_HAIRLINE = 1;
        private static final int LAYER_HEIGHT_PROGRESS_BAR = 5;
        private static final int LAYER_HEIGHT_TAB_SHARING_TOOLBAR = 48;
        private static final int LAYER_HEIGHT_TOP_SCALP = 24;

        private final String mName;
        private final @TopControlType int mType;
        private @ScrollBehavior int mScrollBehavior;
        private final boolean mContributesToTotalHeight;
        private int mHeight;
        private @TopControlVisibility int mVisibility;
        private @Nullable BrowserControlsOffsetTagsInfo mOffsetTagsInfo;
        private int mLatestYOffset = OFFSET_NOT_OBSERVED;
        private int mPrepForAnimationYOffset = OFFSET_NOT_OBSERVED;
        private boolean mAtRestingPosition;

        TestLayer(
                String name,
                @TopControlType int type,
                @TopControlVisibility int visibility,
                @ScrollBehavior int scrollBehavior,
                boolean contributesToTotalHeight,
                int height) {
            mName = name;
            mType = type;
            mVisibility = visibility;
            mScrollBehavior = scrollBehavior;
            mContributesToTotalHeight = contributesToTotalHeight;
            mHeight = height;
        }

        @Override
        public @TopControlType int getTopControlType() {
            return mType;
        }

        @Override
        public @TopControlVisibility int getTopControlVisibility() {
            return mVisibility;
        }

        @Override
        public @ScrollBehavior int getScrollBehavior() {
            return mScrollBehavior;
        }

        @Override
        public boolean contributesToTotalHeight() {
            return mContributesToTotalHeight;
        }

        @Override
        public int getTopControlHeight() {
            return mHeight;
        }

        @Override
        public void updateOffsetTag(@Nullable BrowserControlsOffsetTagsInfo offsetTagsInfo) {
            mOffsetTagsInfo = offsetTagsInfo;
        }

        @Override
        public void onBrowserControlsOffsetUpdate(int layerYOffset, boolean reachRestingPosition) {
            mLatestYOffset = layerYOffset;
            mAtRestingPosition = reachRestingPosition;
        }

        @Override
        public void prepForHeightAdjustmentAnimation(int latestYOffset) {
            mPrepForAnimationYOffset = latestYOffset;
        }

        // Assert methods

        void assertHasOffsetTags(@Nullable BrowserControlsOffsetTagsInfo offsetTagsInfo) {
            assertEquals(
                    mName + " should holds offset tags info.", offsetTagsInfo, mOffsetTagsInfo);
        }

        void assertHasNoOffsetTags() {
            Assert.assertNull(
                    mName + " Unscrollable layer should not have offset tags info.",
                    mOffsetTagsInfo);
        }

        TestLayer assertOffset(int expectedOffset) {
            assertEquals(mName + " has wrong offset.", expectedOffset, mLatestYOffset);

            return this;
        }

        TestLayer assertAtResting(boolean expectedAtResting) {
            assertEquals(
                    mName + " at resting state is different.",
                    expectedAtResting,
                    mAtRestingPosition);
            return this;
        }

        void assertPrepForAnimation(int expectedYOffset) {
            assertEquals(
                    mName + " should have prepForHeightAdjustmentAnimation called.",
                    expectedYOffset,
                    mPrepForAnimationYOffset);
        }

        // Factory methods

        static TestLayer statusIndicatorLayer() {
            return new TestLayer(
                    "STATUS_INDICATOR",
                    TopControlType.STATUS_INDICATOR,
                    TopControlVisibility.VISIBLE,
                    ScrollBehavior.NEVER_SCROLLABLE,
                    /* contributesToTotalHeight= */ true,
                    LAYER_HEIGHT_STATUS_INDICATOR);
        }

        static TestLayer tabStripLayer() {
            return new TestLayer(
                    "TABSTRIP",
                    TopControlType.TABSTRIP,
                    TopControlVisibility.VISIBLE,
                    ScrollBehavior.DEFAULT_SCROLLABLE,
                    /* contributesToTotalHeight= */ true,
                    LAYER_HEIGHT_TAB_STRIP);
        }

        static TestLayer toolbarLayer() {
            return new TestLayer(
                    "TOOLBAR",
                    TopControlType.TOOLBAR,
                    TopControlVisibility.VISIBLE,
                    ScrollBehavior.DEFAULT_SCROLLABLE,
                    /* contributesToTotalHeight= */ true,
                    LAYER_HEIGHT_TOOLBAR);
        }

        static TestLayer bookmarkLayer() {
            return new TestLayer(
                    "BOOKMARK_BAR",
                    TopControlType.BOOKMARK_BAR,
                    TopControlVisibility.VISIBLE,
                    ScrollBehavior.DEFAULT_SCROLLABLE,
                    /* contributesToTotalHeight= */ true,
                    LAYER_HEIGHT_BOOKMARK_BAR);
        }

        static TestLayer hairlineLayer() {
            return new TestLayer(
                    "HAIRLINE",
                    TopControlType.HAIRLINE,
                    TopControlVisibility.VISIBLE,
                    ScrollBehavior.DEFAULT_SCROLLABLE,
                    /* contributesToTotalHeight= */ false,
                    LAYER_HEIGHT_HAIRLINE);
        }

        static TestLayer progressBarLayer() {
            return new TestLayer(
                    "PROGRESS_BAR",
                    TopControlType.PROGRESS_BAR,
                    TopControlVisibility.VISIBLE,
                    ScrollBehavior.DEFAULT_SCROLLABLE,
                    /* contributesToTotalHeight= */ false,
                    LAYER_HEIGHT_PROGRESS_BAR);
        }

        /**
         * Returns a mock layer for {@link TopControlType#TAB_SHARING_TOOLBAR}.
         *
         * <p>Note: Because the tab sharing toolbar sits beneath scrollable controls like {@link
         * TopControlType#TOOLBAR} in {@code STACK_ORDER}, it MUST be configured as {@link
         * ScrollBehavior#DEFAULT_SCROLLABLE}. Placing a non-scrollable (fixed minHeight) banner
         * beneath a scrollable toolbar violates {@link TopControlsStacker} geometrical rules, as
         * scrolling would cause upper toolbars to collapse into or telescope over the lower fixed
         * banner.
         */
        static TestLayer tabSharingToolbarLayer() {
            return new TestLayer(
                    "TAB_SHARING_TOOLBAR",
                    TopControlType.TAB_SHARING_TOOLBAR,
                    TopControlVisibility.VISIBLE,
                    ScrollBehavior.DEFAULT_SCROLLABLE,
                    /* contributesToTotalHeight= */ true,
                    LAYER_HEIGHT_TAB_SHARING_TOOLBAR);
        }

        static TestLayer topScalpLayer() {
            return new TestLayer(
                    "TOP_SCALP",
                    TopControlType.TOP_SCALP,
                    TopControlVisibility.VISIBLE,
                    ScrollBehavior.NEVER_SCROLLABLE,
                    /* contributesToTotalHeight= */ true,
                    LAYER_HEIGHT_TOP_SCALP);
        }

        static TestLayer floatingPillLayer() {
            return new TestLayer(
                    "FLOATING_PILL",
                    TopControlType.FLOATING_PILL,
                    TopControlVisibility.VISIBLE,
                    ScrollBehavior.DEFAULT_SCROLLABLE,
                    /* contributesToTotalHeight= */ false,
                    /* height= */ 0);
        }
    }

    @Mock private BrowserControlsSizer mBrowserControlsSizer;
    @Mock private Context mContext;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private Resources mResources;
    @Mock private DisplayAndroid mDisplayAndroid;

    private final Configuration mConfig = new Configuration();
    private BrowserControlsVisibilityDelegate mVisibilityDelegate;
    private TopControlsStacker mTopControlsStacker;

    @Before
    public void setUp() {
        doReturn(mResources).when(mContext).getResources();
        doReturn(mConfig).when(mResources).getConfiguration();
        doReturn(mDisplayAndroid).when(mWindowAndroid).getDisplay();
        doReturn(1.0f).when(mDisplayAndroid).getDipScale();
        mConfig.screenHeightDp = 800;

        mVisibilityDelegate = new BrowserControlsVisibilityDelegate(BrowserControlsState.BOTH);
        doReturn(true).when(mBrowserControlsSizer).offsetOverridden();
        mTopControlsStacker =
                new TopControlsStacker(
                        mBrowserControlsSizer, mVisibilityDelegate, mContext, mWindowAndroid);
    }

    @Test
    public void testAddRemoveControl() {
        TestLayer toolbar = TestLayer.toolbarLayer();
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);
        assertControlsHeight(100, 0);

        mTopControlsStacker.removeControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);
        assertControlsHeight(0, 0);
    }

    @Test
    public void testHeightCalculation() {
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer tabStrip = TestLayer.tabStripLayer();

        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(150, 0);
    }

    @Test
    public void testHeightCalculation_HiddenControl() {
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer tabStrip = TestLayer.tabStripLayer();

        tabStrip.mVisibility = TopControlVisibility.HIDDEN;

        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(100, 0);
    }

    @Test
    public void testHeightCalculation_DoesNotContributeToTotalHeight() {
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer progressBar = TestLayer.progressBarLayer();

        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(progressBar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(100, 0);
    }

    @Test
    public void testFloatingPill_PlacedBelowAllControls() {
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer bookmarkBar = TestLayer.bookmarkLayer();
        TestLayer progressBar = TestLayer.progressBarLayer();
        TestLayer floatingPill = TestLayer.floatingPillLayer();

        mTopControlsStacker.addControl(floatingPill);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(bookmarkBar);
        mTopControlsStacker.addControl(progressBar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // The floating pill does not add to the controls height and sits at their bottom.
        assertControlsHeight(220, 0);
        progressBar.assertOffset(220);
        floatingPill.assertOffset(220);

        bookmarkBar.mVisibility = TopControlVisibility.HIDDEN;
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(100, 0);
        floatingPill.assertOffset(100);
    }

    @Test
    public void testMinHeightCalculation() {
        TestLayer statusIndicator = TestLayer.statusIndicatorLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();

        mTopControlsStacker.addControl(statusIndicator);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(120, 20);
    }

    @Test(expected = AssertionError.class)
    public void testAddSameControlTwice() {
        TestLayer toolbar = TestLayer.toolbarLayer();
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(toolbar);
    }

    @Test
    public void testRemoveControlNotAdded() {
        TestLayer toolbar = TestLayer.toolbarLayer();
        mTopControlsStacker.removeControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);
        assertControlsHeight(0, 0);
    }

    @Test
    public void testZeroHeightControl() {
        TestLayer progressBar = TestLayer.progressBarLayer();
        mTopControlsStacker.addControl(progressBar);
        mTopControlsStacker.requestLayerUpdateSync(false);
        assertControlsHeight(0, 0);
    }

    @Test
    public void testScrollingDisabled() {
        TestLayer toolbar = TestLayer.toolbarLayer();
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.onOffsetTagsInfoChanged(
                new BrowserControlsOffsetTagsInfo(),
                new BrowserControlsOffsetTagsInfo(),
                BrowserControlsState.SHOWN,
                false);

        mTopControlsStacker.setScrollingDisabled(true);
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(100, 100);
    }

    @Test
    public void testScrollingDisabled_HiddenToShown() {
        TestLayer toolbar = TestLayer.toolbarLayer();
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.setScrollingDisabled(true);
        BrowserControlsOffsetTagsInfo offsetTagsInfo = new BrowserControlsOffsetTagsInfo();
        mTopControlsStacker.onOffsetTagsInfoChanged(
                new BrowserControlsOffsetTagsInfo(),
                offsetTagsInfo,
                BrowserControlsState.HIDDEN,
                false);
        assertControlsHeight(100, 0);
        toolbar.assertHasOffsetTags(offsetTagsInfo);

        // Simulate a browser controls state change without offset tag update.
        reset(mBrowserControlsSizer);

        mVisibilityDelegate.set(BrowserControlsState.SHOWN);
        assertControlsHeight(100, 100);
        toolbar.assertHasNoOffsetTags();
    }

    @Test
    public void testScrollingDisabled_OffsetTagsInfoChanged() {
        TestLayer toolbar = TestLayer.toolbarLayer();
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.setScrollingDisabled(true);
        mTopControlsStacker.requestLayerUpdateSync(false);
        assertControlsHeight(100, 100);
        reset(mBrowserControlsSizer);

        mTopControlsStacker.onOffsetTagsInfoChanged(
                new BrowserControlsOffsetTagsInfo(),
                new BrowserControlsOffsetTagsInfo(),
                BrowserControlsState.BOTH,
                false);
        assertControlsHeight(100, 100);
        toolbar.assertHasNoOffsetTags();
    }

    @Test
    public void testOffsetTagsInfo_MultipleLayers() {
        BrowserControlsOffsetTagsInfo offsetTagsInfo = new BrowserControlsOffsetTagsInfo();
        mTopControlsStacker.onOffsetTagsInfoChanged(
                new BrowserControlsOffsetTagsInfo(),
                offsetTagsInfo,
                BrowserControlsState.BOTH,
                false);

        TestLayer statusIndicator = TestLayer.statusIndicatorLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();

        mTopControlsStacker.addControl(statusIndicator);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(120, 20);
        statusIndicator.assertHasNoOffsetTags();
        toolbar.assertHasOffsetTags(offsetTagsInfo);
    }

    @Test
    public void testOffsetTagsInfo_ChangeConstraints() {
        BrowserControlsOffsetTagsInfo offsetTagsInfo = new BrowserControlsOffsetTagsInfo();
        mTopControlsStacker.onOffsetTagsInfoChanged(
                new BrowserControlsOffsetTagsInfo(),
                offsetTagsInfo,
                BrowserControlsState.BOTH,
                false);

        TestLayer toolbar = TestLayer.toolbarLayer();
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(100, 0);
        toolbar.assertHasOffsetTags(offsetTagsInfo);

        BrowserControlsOffsetTagsInfo newOffsetTagsInfo = new BrowserControlsOffsetTagsInfo();
        mTopControlsStacker.onOffsetTagsInfoChanged(
                offsetTagsInfo, newOffsetTagsInfo, BrowserControlsState.SHOWN, false);
        // Assert new offset tags are populated.
        toolbar.assertHasOffsetTags(newOffsetTagsInfo);
    }

    @Test
    public void getHeightFromLayerToTop() {
        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer bookmarkBar = TestLayer.bookmarkLayer();
        TestLayer hairline = TestLayer.hairlineLayer();
        TestLayer progressBar = TestLayer.progressBarLayer();

        tabStrip.mVisibility = TopControlVisibility.HIDDEN;

        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(bookmarkBar);
        mTopControlsStacker.addControl(hairline);
        mTopControlsStacker.addControl(progressBar);

        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(220, 0);

        assertEquals(0, mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TABSTRIP));
        assertEquals(0, mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TOOLBAR));
        assertEquals(100, mTopControlsStacker.getHeightFromLayerToTop(TopControlType.BOOKMARK_BAR));
        assertEquals(220, mTopControlsStacker.getHeightFromLayerToTop(TopControlType.HAIRLINE));
        assertEquals(220, mTopControlsStacker.getHeightFromLayerToTop(TopControlType.PROGRESS_BAR));
    }

    @Test
    public void getHeightFromLayerBottomToTop() {
        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer bookmarkBar = TestLayer.bookmarkLayer();
        TestLayer hairline = TestLayer.hairlineLayer();
        TestLayer progressBar = TestLayer.progressBarLayer();

        tabStrip.mVisibility = TopControlVisibility.HIDDEN;

        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(bookmarkBar);
        mTopControlsStacker.addControl(hairline);
        mTopControlsStacker.addControl(progressBar);

        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(220, 0);

        assertEquals(0, mTopControlsStacker.getHeightFromLayerBottomToTop(TopControlType.TABSTRIP));
        assertEquals(
                100, mTopControlsStacker.getHeightFromLayerBottomToTop(TopControlType.TOOLBAR));
        assertEquals(
                220,
                mTopControlsStacker.getHeightFromLayerBottomToTop(TopControlType.BOOKMARK_BAR));
        assertEquals(
                220, mTopControlsStacker.getHeightFromLayerBottomToTop(TopControlType.HAIRLINE));
        assertEquals(
                220,
                mTopControlsStacker.getHeightFromLayerBottomToTop(TopControlType.PROGRESS_BAR));

        // When tabStrip is visible, its height (50) is included.
        tabStrip.mVisibility = TopControlVisibility.VISIBLE;
        mTopControlsStacker.requestLayerUpdateSync(false);
        assertControlsHeight(270, 0);

        assertEquals(
                50, mTopControlsStacker.getHeightFromLayerBottomToTop(TopControlType.TABSTRIP));
        assertEquals(
                150, mTopControlsStacker.getHeightFromLayerBottomToTop(TopControlType.TOOLBAR));
        assertEquals(
                270,
                mTopControlsStacker.getHeightFromLayerBottomToTop(TopControlType.BOOKMARK_BAR));
    }

    @Test
    public void testIsLayerAtBottom() {
        // Create test layers. The bookmark bar is hidden, and the hairline is visible but does not
        // contribute to total height, so neither will prevent the above from being bottom layer.
        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer bookmarkBar = TestLayer.bookmarkLayer();

        bookmarkBar.mVisibility = TopControlVisibility.HIDDEN;

        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(bookmarkBar);

        Assert.assertFalse(
                "Layer is not at bottom if it has layers below it.",
                mTopControlsStacker.isLayerAtBottom(TopControlType.TABSTRIP));
        Assert.assertTrue(
                "Layer is at bottom if it has no visible height-contributing layers below it.",
                mTopControlsStacker.isLayerAtBottom(TopControlType.TOOLBAR));

        Assert.assertFalse(
                "Layers not in the current stack can never be at the bottom.",
                mTopControlsStacker.isLayerAtBottom(TopControlType.HAIRLINE));
    }

    @Test
    public void repositionLayer_Scroll_TwoScrollable() {
        var simulator = new TestBrowserControlsOffsetHelper();

        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();

        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // Resting position.
        tabStrip.assertOffset(0);
        toolbar.assertOffset(50);

        // Scroll until fully hidden.
        simulator.scrollBy(-20);
        tabStrip.assertOffset(-20);
        toolbar.assertOffset(30);

        simulator.scrollBy(-30);
        tabStrip.assertOffset(-50);
        toolbar.assertOffset(0);

        simulator.scrollBy(-100);
        tabStrip.assertOffset(-50);
        toolbar.assertOffset(-100);

        // Scroll to fully shown.
        simulator.scrollBy(80);
        tabStrip.assertOffset(-50);
        toolbar.assertOffset(-20);

        simulator.scrollBy(40);
        tabStrip.assertOffset(-30);
        toolbar.assertOffset(20);

        simulator.scrollBy(30);
        tabStrip.assertOffset(0);
        toolbar.assertOffset(50);
    }

    @Test
    public void repositionLayer_Scroll_OneScrollableOneNonScrollable() {
        TestLayer statusIndicator = TestLayer.statusIndicatorLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();

        mTopControlsStacker.addControl(statusIndicator);
        mTopControlsStacker.addControl(toolbar);

        // Initiate the simulator and sets the correct offset for mocks.
        var simulator = new TestBrowserControlsOffsetHelper(0, 50);

        mTopControlsStacker.requestLayerUpdateSync(false);

        // Resting position.
        statusIndicator.assertOffset(0);
        toolbar.assertOffset(20);

        // Scroll to hide layer.
        simulator.scrollBy(-20);
        statusIndicator.assertOffset(0);
        toolbar.assertOffset(0);

        simulator.scrollBy(-30);
        statusIndicator.assertOffset(0);
        toolbar.assertOffset(-30);

        simulator.scrollBy(-50);
        statusIndicator.assertOffset(0);
        toolbar.assertOffset(-80);

        // Scroll to re-show the layer.
        simulator.scrollBy(30);
        statusIndicator.assertOffset(0);
        toolbar.assertOffset(-50);

        simulator.scrollBy(30);
        statusIndicator.assertOffset(0);
        toolbar.assertOffset(-20);

        simulator.scrollBy(40);
        statusIndicator.assertOffset(0);
        toolbar.assertOffset(20);
    }

    @Test
    public void repositionLayer_Scroll_NotRequestingNewFrame() {
        var simulator = new TestBrowserControlsOffsetHelper();
        simulator.setRequestNewFrame(false);

        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();

        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // Resting position.
        tabStrip.assertOffset(0);
        toolbar.assertOffset(50);

        // Scroll, the layers should hold the same offset since no new frame is requested.
        // However, the layers should get the signal they are not at resting.
        simulator.scrollBy(-20);
        tabStrip.assertOffset(0).assertAtResting(false);
        toolbar.assertOffset(50).assertAtResting(false);

        simulator.scrollBy(-130);
        tabStrip.assertOffset(0).assertAtResting(true);
        toolbar.assertOffset(50).assertAtResting(true);

        // Scroll to fully shown.
        simulator.scrollBy(80);
        tabStrip.assertOffset(0).assertAtResting(false);
        toolbar.assertOffset(50).assertAtResting(false);

        simulator.scrollBy(70);
        tabStrip.assertOffset(0).assertAtResting(true);
        toolbar.assertOffset(50).assertAtResting(true);
    }

    @Test
    public void repositionLayer_ChangeConstraintShouldPostOffsetToLayers() {
        var simulator = new TestBrowserControlsOffsetHelper();
        simulator.setRequestNewFrame(false);

        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();

        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // Resting position.
        tabStrip.assertOffset(0);
        toolbar.assertOffset(50);

        // Scroll, the layers should hold the same offset since no new frame is requested.
        // However, the layers should get the signal they are not at resting.
        simulator.scrollBy(-20);
        tabStrip.assertOffset(0).assertAtResting(false);
        toolbar.assertOffset(50).assertAtResting(false);

        simulator.scrollBy(-130);
        tabStrip.assertOffset(0).assertAtResting(true);
        toolbar.assertOffset(50).assertAtResting(true);

        // At this point, the layers should be fully hidden now. However, if visibility constraint
        // changed for the stacker, the layers should receive new offset at their hidden position.
        simulator.setRequestNewFrame(true);
        simulator.commitCurrentOffset();
        tabStrip.assertOffset(-50).assertAtResting(true);
        toolbar.assertOffset(-100).assertAtResting(true);
    }

    @Test
    public void repositionLayer_ChangeHeight_HideTopLayer() {
        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer progressBar = TestLayer.progressBarLayer();

        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(progressBar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // Resting position.
        assertControlsHeight(150, 0);
        tabStrip.assertOffset(0);
        toolbar.assertOffset(50);
        progressBar.assertOffset(150);

        // Hide tab strip - other layers should move up.
        tabStrip.mVisibility = TopControlVisibility.HIDDEN;
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(100, 0);
        tabStrip.assertOffset(-50);
        toolbar.assertOffset(0);
        progressBar.assertOffset(100);
    }

    @Test
    public void repositionLayer_ChangeHeight_HideTopLayerWithMinHeight() {
        TestLayer statusIndicator = TestLayer.statusIndicatorLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer progressBar = TestLayer.progressBarLayer();

        mTopControlsStacker.addControl(statusIndicator);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(progressBar);

        var simulator = new TestBrowserControlsOffsetHelper(0, 20);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // Resting position.
        assertControlsHeight(120, 20);
        statusIndicator.assertOffset(0);
        toolbar.assertOffset(20);
        progressBar.assertOffset(120);

        // Hide tab strip - other layers should move up.
        statusIndicator.mVisibility = TopControlVisibility.HIDDEN;
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(100, 0);
        statusIndicator.assertOffset(-20);
        toolbar.assertOffset(0);
        progressBar.assertOffset(100);
    }

    @Test
    public void repositionLayer_ChangeHeight_HideMidLayer() {
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer bookmark = TestLayer.bookmarkLayer();
        TestLayer progressBar = TestLayer.progressBarLayer();

        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(bookmark);
        mTopControlsStacker.addControl(progressBar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // Resting position.
        assertControlsHeight(220, 0);
        toolbar.assertOffset(0);
        bookmark.assertOffset(100);
        progressBar.assertOffset(220);

        // Hide bookmark - other layers should move up, top layer remains
        bookmark.mVisibility = TopControlVisibility.HIDDEN;
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(100, 0);
        toolbar.assertOffset(0);
        bookmark.assertOffset(-120);
        progressBar.assertOffset(100);
    }

    @Test
    public void repositionLayer_ChangeHeight_HideBottomLayer() {
        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer bookmark = TestLayer.bookmarkLayer();

        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(bookmark);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // Resting position.
        assertControlsHeight(270, 0);
        tabStrip.assertOffset(0);
        toolbar.assertOffset(50);
        bookmark.assertOffset(150);

        // Hide bookmark - other layers should move up, top layer remains
        bookmark.mVisibility = TopControlVisibility.HIDDEN;
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(150, 0);
        tabStrip.assertOffset(0);
        toolbar.assertOffset(50);
        bookmark.assertOffset(-120);
    }

    @Test
    public void repositionLayer_ChangeHeight_LayerChangeHeight() {
        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer bookmark = TestLayer.bookmarkLayer();

        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(bookmark);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // Resting position.
        assertControlsHeight(270, 0);
        tabStrip.assertOffset(0);
        toolbar.assertOffset(50);
        bookmark.assertOffset(150); // Initially hidden

        // Tab strip height grow.
        tabStrip.mHeight += 10;
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(280, 0);
        tabStrip.assertOffset(0);
        toolbar.assertOffset(60);
        bookmark.assertOffset(160);
    }

    @Test
    public void repositionLayer_ChangeHeight_AddTopLayer() {
        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer progressBar = TestLayer.progressBarLayer();

        tabStrip.mVisibility = TopControlVisibility.HIDDEN;

        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(progressBar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // Resting position.

        assertControlsHeight(100, 0);
        tabStrip.assertOffset(-50); // Initially hidden
        toolbar.assertOffset(0);
        progressBar.assertOffset(100);

        // Hide tab strip - other layers should move up.
        tabStrip.mVisibility = TopControlVisibility.VISIBLE;
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(150, 0);
        tabStrip.assertOffset(0);
        toolbar.assertOffset(50);
        progressBar.assertOffset(150);
    }

    @Test
    public void repositionLayer_ChangeHeight_AddTopLayerMinHeight() {
        var simulator = new TestBrowserControlsOffsetHelper();
        TestLayer statusIndicator = TestLayer.statusIndicatorLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer progressBar = TestLayer.progressBarLayer();

        statusIndicator.mVisibility = TopControlVisibility.HIDDEN;

        mTopControlsStacker.addControl(statusIndicator);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(progressBar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // Resting position.
        assertControlsHeight(100, 0);
        statusIndicator.assertOffset(-20); // Initially hidden
        toolbar.assertOffset(0);
        progressBar.assertOffset(100);

        // Hide tab strip - other layers should move up.
        statusIndicator.mVisibility = TopControlVisibility.VISIBLE;
        mTopControlsStacker.requestLayerUpdateSync(false);

        // Simulate the controls reaches the resting state.
        simulator.driveMinHeightOffsetBy(20);

        assertControlsHeight(120, 20);
        statusIndicator.assertOffset(0);
        toolbar.assertOffset(20);
        progressBar.assertOffset(120);
    }

    @Test
    public void repositionLayer_ChangeHeight_AddBottomLayer() {
        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer bookmark = TestLayer.bookmarkLayer();

        bookmark.mVisibility = TopControlVisibility.HIDDEN;

        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(bookmark);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // Resting position.
        tabStrip.assertOffset(0);
        toolbar.assertOffset(50);
        bookmark.assertOffset(-120); // Initially hidden

        // Hide tab strip - other layers should move up.
        bookmark.mVisibility = TopControlVisibility.VISIBLE;
        mTopControlsStacker.requestLayerUpdateSync(false);

        tabStrip.assertOffset(0);
        toolbar.assertOffset(50);
        bookmark.assertOffset(150);
    }

    @Test
    public void repositionLayer_ChangeHeight_AddBottomLayer_ScrollDisabled() {
        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer bookmark = TestLayer.bookmarkLayer();

        mTopControlsStacker.setScrollingDisabled(true);
        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // All layers should be at resting.
        assertControlsHeight(150, 150);
        tabStrip.assertOffset(0).assertAtResting(true);
        toolbar.assertOffset(50).assertAtResting(true);

        var simulator = new TestBrowserControlsOffsetHelper(0, 150);
        simulator.commitCurrentOffset();
        tabStrip.assertOffset(0).assertAtResting(true);
        toolbar.assertOffset(50).assertAtResting(true);

        mTopControlsStacker.addControl(bookmark);
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(270, 270);
        tabStrip.assertOffset(0).assertAtResting(true);
        toolbar.assertOffset(50).assertAtResting(true);
        bookmark.assertOffset(150).assertAtResting(true);

        simulator.driveMinHeightOffsetBy(120);
        tabStrip.assertOffset(0).assertAtResting(true);
        toolbar.assertOffset(50).assertAtResting(true);
        bookmark.assertOffset(150).assertAtResting(true);
    }

    @Test
    public void testPrepForAnimation() {
        doReturn(false).when(mBrowserControlsSizer).offsetOverridden();

        var simulator = new TestBrowserControlsOffsetHelper();
        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();

        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);
        simulator.commitCurrentOffset();

        // Animate hiding tab strip. The call to prepForAnimation should happen here.
        tabStrip.mVisibility = TopControlVisibility.HIDING_TOP_ANCHOR;
        mTopControlsStacker.requestLayerUpdateSync(true);

        // Both layers should have their prepForHeightAdjustmentAnimation called.
        tabStrip.assertPrepForAnimation(0);
        toolbar.assertPrepForAnimation(50);
    }

    @Test
    public void testPrepForAnimation_ControlsScrolledOff() {
        doReturn(false).when(mBrowserControlsSizer).offsetOverridden();

        var simulator = new TestBrowserControlsOffsetHelper();
        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();

        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);
        simulator.commitCurrentOffset();

        // Scroll when toolbar and tab strip all hidden.
        simulator.scrollBy(-150);

        tabStrip.assertOffset(-50).assertAtResting(true);
        toolbar.assertOffset(-100).assertAtResting(true);

        // Animate hiding tab strip. The call to prepForAnimation should happen here.
        tabStrip.mVisibility = TopControlVisibility.HIDING_TOP_ANCHOR;
        mTopControlsStacker.requestLayerUpdateSync(true);

        // Both layers should have their prepForHeightAdjustmentAnimation called.
        tabStrip.assertPrepForAnimation(-50);
        toolbar.assertPrepForAnimation(-100);
    }

    @Test
    public void testPrepForAnimation_NoAnimation() {
        doReturn(false).when(mBrowserControlsSizer).offsetOverridden();

        var simulator = new TestBrowserControlsOffsetHelper();
        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();

        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);
        simulator.commitCurrentOffset();

        // Animate hiding tab strip. The call to prepForAnimation should not happen here.
        tabStrip.mVisibility = TopControlVisibility.HIDING_TOP_ANCHOR;
        mTopControlsStacker.requestLayerUpdateSync(false);

        // Both layers should not have their prepForHeightAdjustmentAnimation called.
        tabStrip.assertPrepForAnimation(OFFSET_NOT_OBSERVED);
        toolbar.assertPrepForAnimation(OFFSET_NOT_OBSERVED);
    }

    @Test
    public void repositionLayer_Animate_ShowingTopAnchor() {
        // For this test case, we'll assume the render can respond to the animation.
        doReturn(false).when(mBrowserControlsSizer).offsetOverridden();

        var simulator = new TestBrowserControlsOffsetHelper();
        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();

        tabStrip.mVisibility = TopControlVisibility.HIDDEN;

        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // This step is needed as this test disabled the offsetOverridden.
        // So the toolbar layer can receive the correct offsets.
        simulator.commitCurrentOffset();

        assertControlsHeight(100, 0);
        tabStrip.assertOffset(-50);
        toolbar.assertOffset(0);

        // Add tab strip into the stacker, and animate showing.
        tabStrip.mVisibility = TopControlVisibility.SHOWING_TOP_ANCHOR;
        mTopControlsStacker.requestLayerUpdateSync(true);

        // The height should be updated. However, because browser controls did not dispatch new
        // offsets, the layers should stay as is.
        assertControlsHeight(150, 0);
        tabStrip.assertOffset(-50).assertAtResting(true);
        toolbar.assertOffset(0).assertAtResting(true);

        // The first frame, layers should still stay where they are at.
        simulator.prepHeightChangeAnimation(100, 150, 0, 0);
        tabStrip.assertOffset(0).assertAtResting(false);
        toolbar.assertOffset(0).assertAtResting(false);

        simulator.advanceAnimationBy(30);
        tabStrip.assertOffset(0).assertAtResting(false);
        toolbar.assertOffset(30).assertAtResting(false);

        simulator.advanceAnimationBy(20);
        tabStrip.assertOffset(0).assertAtResting(true);
        toolbar.assertOffset(50).assertAtResting(true);
    }

    @Test
    public void repositionLayer_Animate_HidingTopAnchor() {
        // For this test case, we'll assume the render can respond to the animation.
        doReturn(false).when(mBrowserControlsSizer).offsetOverridden();

        var simulator = new TestBrowserControlsOffsetHelper();
        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();

        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // This step is needed as this test disabled the offsetOverridden.
        // So the toolbar layer can receive the correct offsets.
        simulator.commitCurrentOffset();

        assertControlsHeight(150, 0);
        tabStrip.assertOffset(0);
        toolbar.assertOffset(50);

        tabStrip.mVisibility = TopControlVisibility.HIDING_TOP_ANCHOR;
        mTopControlsStacker.requestLayerUpdateSync(true);

        // The height should be updated. However, because browser controls did not dispatch new
        // offsets, the layers should stay as is.
        assertControlsHeight(100, 0);
        tabStrip.assertOffset(0).assertAtResting(true);
        toolbar.assertOffset(50).assertAtResting(true);

        // The first frame, layers should still stay where they are at.
        simulator.prepHeightChangeAnimation(150, 100, 0, 0);
        tabStrip.assertOffset(0).assertAtResting(false);
        toolbar.assertOffset(50).assertAtResting(false);

        // Progress moved by 30px. delta being negative because layers should move up.
        simulator.advanceAnimationBy(-30);
        tabStrip.assertOffset(0).assertAtResting(false);
        toolbar.assertOffset(20).assertAtResting(false);

        simulator.advanceAnimationBy(-20);
        tabStrip.assertOffset(-50)
                .assertAtResting(true); // Tab strip being put to the resting position.
        toolbar.assertOffset(0).assertAtResting(true);
    }

    @Test
    public void repositionLayer_Animate_ShowingBottomAnchor() {
        // For this test case, we'll assume the render can respond to the animation.
        doReturn(false).when(mBrowserControlsSizer).offsetOverridden();

        var simulator = new TestBrowserControlsOffsetHelper();
        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer bookmarkBar = TestLayer.bookmarkLayer();

        bookmarkBar.mVisibility = TopControlVisibility.HIDDEN;

        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(bookmarkBar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // This step is needed as this test disabled the offsetOverridden.
        // So the toolbar layer can receive the correct offsets.
        simulator.commitCurrentOffset();

        assertControlsHeight(150, 0);
        tabStrip.assertOffset(0);
        toolbar.assertOffset(50);
        bookmarkBar.assertOffset(-120);

        bookmarkBar.mVisibility = TopControlVisibility.SHOWING_BOTTOM_ANCHOR;
        mTopControlsStacker.requestLayerUpdateSync(true);

        // The height should be updated. However, because browser controls did not dispatch new
        // offsets, the layers should stay as is.
        assertControlsHeight(270, 0);
        tabStrip.assertOffset(0).assertAtResting(true);
        toolbar.assertOffset(50).assertAtResting(true);
        bookmarkBar.assertOffset(-120).assertAtResting(true);

        // The first frame, layers should still stay where they are at.
        simulator.prepHeightChangeAnimation(150, 270, 0, 0);
        tabStrip.assertOffset(0).assertAtResting(false);
        toolbar.assertOffset(50).assertAtResting(false);
        bookmarkBar.assertOffset(30).assertAtResting(false);

        simulator.advanceAnimationBy(60);
        tabStrip.assertOffset(0).assertAtResting(false);
        toolbar.assertOffset(50).assertAtResting(false);
        bookmarkBar.assertOffset(90).assertAtResting(false);

        simulator.advanceAnimationBy(60);
        tabStrip.assertOffset(0).assertAtResting(true);
        toolbar.assertOffset(50).assertAtResting(true);
        bookmarkBar.assertOffset(150).assertAtResting(true);
    }

    @Test
    public void repositionLayer_Animate_HidingBottomAnchor() {
        // For this test case, we'll assume the render can respond to the animation.
        doReturn(false).when(mBrowserControlsSizer).offsetOverridden();

        var simulator = new TestBrowserControlsOffsetHelper();
        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer bookmarkBar = TestLayer.bookmarkLayer();

        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(bookmarkBar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // This step is needed as this test disabled the offsetOverridden.
        // So the toolbar layer can receive the correct offsets.
        simulator.commitCurrentOffset();

        assertControlsHeight(270, 0);
        tabStrip.assertOffset(0);
        toolbar.assertOffset(50);
        bookmarkBar.assertOffset(150);

        bookmarkBar.mVisibility = TopControlVisibility.HIDING_BOTTOM_ANCHOR;
        mTopControlsStacker.requestLayerUpdateSync(true);

        // The height should be updated. However, because browser controls did not dispatch new
        // offsets, the layers should stay as is.
        assertControlsHeight(150, 0);
        tabStrip.assertOffset(0).assertAtResting(true);
        toolbar.assertOffset(50).assertAtResting(true);
        bookmarkBar.assertOffset(150).assertAtResting(true);

        simulator.prepHeightChangeAnimation(270, 150, 0, 0);
        tabStrip.assertOffset(0).assertAtResting(false);
        toolbar.assertOffset(50).assertAtResting(false);
        bookmarkBar.assertOffset(150).assertAtResting(false);

        simulator.advanceAnimationBy(-60);
        tabStrip.assertOffset(0).assertAtResting(false);
        toolbar.assertOffset(50).assertAtResting(false);
        bookmarkBar.assertOffset(90).assertAtResting(false);

        simulator.advanceAnimationBy(-60);
        tabStrip.assertOffset(0).assertAtResting(true);
        toolbar.assertOffset(50).assertAtResting(true);
        bookmarkBar
                .assertOffset(-120)
                .assertAtResting(true); // Bookmarks bar being put to resting position
    }

    @Test
    public void repositionLayer_Animate_HidingBottomAnchorMinHeight() {
        // For this test case, we'll assume the render can respond to the animation.
        doReturn(false).when(mBrowserControlsSizer).offsetOverridden();

        TestLayer statusIndicator = TestLayer.statusIndicatorLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();

        mTopControlsStacker.addControl(statusIndicator);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // This step is needed as this test disabled the offsetOverridden.
        // So the toolbar layer can receive the correct offsets.
        var simulator = new TestBrowserControlsOffsetHelper(0, 20);
        simulator.commitCurrentOffset();

        assertControlsHeight(120, 20);
        statusIndicator.assertOffset(0);
        toolbar.assertOffset(20);

        statusIndicator.mVisibility = TopControlVisibility.HIDING_BOTTOM_ANCHOR;
        mTopControlsStacker.requestLayerUpdateSync(true);

        // The height should be updated. However, because browser controls did not dispatch new
        // offsets, the layers should stay as is.
        assertControlsHeight(100, 0);
        statusIndicator.assertOffset(0).assertAtResting(true);
        toolbar.assertOffset(20).assertAtResting(true);

        simulator.prepHeightChangeAnimation(120, 100, 20, 0);
        statusIndicator.assertOffset(0).assertAtResting(false);
        toolbar.assertOffset(20).assertAtResting(false);

        simulator.advanceAnimationBy(-5);
        statusIndicator.assertOffset(-5).assertAtResting(false);
        toolbar.assertOffset(15).assertAtResting(false);

        simulator.advanceAnimationBy(-15);
        statusIndicator.assertOffset(-20).assertAtResting(true);
        toolbar.assertOffset(0).assertAtResting(true);
    }

    @Test
    public void repositionLayer_Animate_ShowingBottomAnchorMinHeight() {
        // For this test case, we'll assume the render can respond to the animation.
        doReturn(false).when(mBrowserControlsSizer).offsetOverridden();

        var simulator = new TestBrowserControlsOffsetHelper();
        TestLayer statusIndicator = TestLayer.statusIndicatorLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();

        statusIndicator.mVisibility = TopControlVisibility.HIDDEN;

        mTopControlsStacker.addControl(statusIndicator);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // This step is needed as this test disabled the offsetOverridden.
        // So the toolbar layer can receive the correct offsets.
        simulator.commitCurrentOffset();

        assertControlsHeight(100, 0);
        statusIndicator.assertOffset(-20);
        toolbar.assertOffset(0);

        statusIndicator.mVisibility = TopControlVisibility.SHOWING_BOTTOM_ANCHOR;
        mTopControlsStacker.requestLayerUpdateSync(true);

        // The height should be updated. However, because browser controls did not dispatch new
        // offsets, the layers should stay as is.
        assertControlsHeight(120, 20);
        statusIndicator.assertOffset(-20).assertAtResting(true);
        toolbar.assertOffset(0).assertAtResting(true);

        // The first frame, layers should still stay where they are at.
        simulator.prepHeightChangeAnimation(100, 120, 0, 20);
        statusIndicator.assertOffset(-20).assertAtResting(false);
        toolbar.assertOffset(0).assertAtResting(false);

        simulator.advanceAnimationBy(5);
        statusIndicator.assertOffset(-15).assertAtResting(false);
        toolbar.assertOffset(5).assertAtResting(false);

        simulator.advanceAnimationBy(15);
        statusIndicator.assertOffset(0).assertAtResting(true);
        toolbar.assertOffset(20).assertAtResting(true);
    }

    @Test
    public void repositionLayer_Animate_HidingBottomAnchorMinHeight_RestingAtMinHeight() {
        // For this test case, we'll assume the render can respond to the animation.
        doReturn(false).when(mBrowserControlsSizer).offsetOverridden();

        TestLayer statusIndicator = TestLayer.statusIndicatorLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();

        mTopControlsStacker.addControl(statusIndicator);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // This step is needed as this test disabled the offsetOverridden.
        // So the toolbar layer can receive the correct offsets.
        var simulator = new TestBrowserControlsOffsetHelper(-100, 20);
        simulator.commitCurrentOffset();

        assertControlsHeight(120, 20);
        statusIndicator.assertOffset(0);
        toolbar.assertOffset(-80);

        statusIndicator.mVisibility = TopControlVisibility.HIDING_BOTTOM_ANCHOR;
        mTopControlsStacker.requestLayerUpdateSync(true);

        // The height should be updated. However, because browser controls did not dispatch new
        // offsets, the layers should stay as is.
        assertControlsHeight(100, 0);
        statusIndicator.assertOffset(0).assertAtResting(true);
        toolbar.assertOffset(-80).assertAtResting(true);

        simulator.prepHeightChangeAnimation(120, 100, 20, 0);
        statusIndicator.assertOffset(0).assertAtResting(false);
        toolbar.assertOffset(-80).assertAtResting(false);

        simulator.advanceAnimationBy(-5);
        statusIndicator.assertOffset(-5).assertAtResting(false);
        toolbar.assertOffset(-85).assertAtResting(false);

        simulator.advanceAnimationBy(-15);
        statusIndicator.assertOffset(-20).assertAtResting(true);
        toolbar.assertOffset(-100).assertAtResting(true);
    }

    @Test
    public void repositionLayer_Animate_ShowingBottomAnchorMinHeight_RestingAtMinHeight() {
        // For this test case, we'll assume the render can respond to the animation.
        doReturn(false).when(mBrowserControlsSizer).offsetOverridden();

        TestLayer statusIndicator = TestLayer.statusIndicatorLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();

        statusIndicator.mVisibility = TopControlVisibility.HIDDEN;

        mTopControlsStacker.addControl(statusIndicator);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // This simulates that the toolbar is already scrolled off.
        var simulator = new TestBrowserControlsOffsetHelper(-100, 0);
        simulator.commitCurrentOffset();

        assertControlsHeight(100, 0);
        statusIndicator.assertOffset(-20);
        toolbar.assertOffset(-100);

        statusIndicator.mVisibility = TopControlVisibility.SHOWING_BOTTOM_ANCHOR;
        mTopControlsStacker.requestLayerUpdateSync(true);

        // The height should be updated. However, because browser controls did not dispatch new
        // offsets, the layers should stay as is.
        assertControlsHeight(120, 20);
        statusIndicator.assertOffset(-20).assertAtResting(true);
        toolbar.assertOffset(-100).assertAtResting(true);

        // The first frame, layers should still stay  where they are at.
        simulator.prepHeightChangeAnimation(100, 120, 0, 20);
        statusIndicator.assertOffset(-20).assertAtResting(false);
        toolbar.assertOffset(-100).assertAtResting(false);

        simulator.advanceAnimationBy(5);
        statusIndicator.assertOffset(-15).assertAtResting(false);
        toolbar.assertOffset(-95).assertAtResting(false);

        simulator.advanceAnimationBy(15);
        statusIndicator.assertOffset(0).assertAtResting(true);
        toolbar.assertOffset(-80).assertAtResting(true);
    }

    private void assertControlsHeight(int totalHeight, int minHeight) {
        assertEquals(
                "Total height does not match.",
                totalHeight,
                mTopControlsStacker.getVisibleTopControlsTotalHeight());
        assertEquals(
                "Total minHeight does not match.",
                minHeight,
                mTopControlsStacker.getVisibleTopControlsMinHeight());
        verify(mBrowserControlsSizer, atLeastOnce()).setTopControlsHeight(totalHeight, minHeight);
    }

    @Test
    public void requestLayerUpdatePost_multipleCalls() {
        mTopControlsStacker = spy(mTopControlsStacker);
        doNothing().when(mTopControlsStacker).updateLayersInternally(anyBoolean(), anyBoolean());

        // Call requestLayerUpdatePost multiple times.
        mTopControlsStacker.requestLayerUpdatePost(false);
        mTopControlsStacker.requestLayerUpdatePost(true);

        // Verify that requestLayerUpdateSync has not been called yet.
        verify(mTopControlsStacker, never()).updateLayersInternally(anyBoolean(), anyBoolean());

        // Execute the posted runnable.
        RobolectricUtil.runAllBackgroundAndUi();

        // Verify that requestLayerUpdateSync is called only once with animate=true.
        verify(mTopControlsStacker, times(1)).updateLayersInternally(true, true);
    }

    // Helper class to store the current offset during test cases.
    // Note that these methods are meant to be used as helper. This class does not validates the
    // input states.
    private class TestBrowserControlsOffsetHelper {

        private int mCurrentTopOffset;
        private int mCurrentTopControlsMinHeightOffset;

        private int mTargetMinHeight;
        private boolean mRequestNewFrame = true;

        TestBrowserControlsOffsetHelper() {
            this(0, 0);
        }

        TestBrowserControlsOffsetHelper(int startTopOffset, int startTopMinHeightOffset) {
            mCurrentTopOffset = startTopOffset;
            mCurrentTopControlsMinHeightOffset = startTopMinHeightOffset;
            doReturn(startTopOffset).when(mBrowserControlsSizer).getTopControlOffset();
            doReturn(startTopMinHeightOffset)
                    .when(mBrowserControlsSizer)
                    .getTopControlsMinHeightOffset();
        }

        public void setRequestNewFrame(boolean requestNewFrame) {
            mRequestNewFrame = requestNewFrame;
        }

        /** Simulate scroll the offset by delta. */
        public void scrollBy(int delta) {
            mCurrentTopOffset += delta;
            commitCurrentOffset();
        }

        public void driveMinHeightOffsetBy(int delta) {
            mCurrentTopControlsMinHeightOffset += delta;
            commitCurrentOffset();
        }

        public void prepHeightChangeAnimation(
                int startHeight, int endHeight, int startMinHeight, int endMinHeight) {
            mCurrentTopOffset = mCurrentTopOffset + startHeight - endHeight;
            mCurrentTopControlsMinHeightOffset = startMinHeight;
            mTargetMinHeight = endMinHeight;

            commitCurrentOffset();
        }

        public void advanceAnimationBy(int deltaOffset) {
            if (deltaOffset > 0) {
                // Delta > 0, controls moving down. offset <= 0
                mCurrentTopOffset = mCurrentTopOffset + deltaOffset;
                mCurrentTopControlsMinHeightOffset =
                        Math.min(
                                mTargetMinHeight, mCurrentTopControlsMinHeightOffset + deltaOffset);
            } else {
                // Delta < 0, controls moving up. offset >= 0
                mCurrentTopOffset = mCurrentTopOffset + deltaOffset;
                mCurrentTopControlsMinHeightOffset =
                        Math.max(
                                mTargetMinHeight, mCurrentTopControlsMinHeightOffset + deltaOffset);
            }

            commitCurrentOffset();
        }

        private void commitCurrentOffset() {
            doReturn(mCurrentTopOffset).when(mBrowserControlsSizer).getTopControlOffset();
            doReturn(mCurrentTopControlsMinHeightOffset)
                    .when(mBrowserControlsSizer)
                    .getTopControlsMinHeightOffset();
            mTopControlsStacker.onControlsOffsetChanged(
                    mCurrentTopOffset,
                    mCurrentTopControlsMinHeightOffset,
                    /* topControlsMinHeightChanged= */ false,
                    0,
                    0,
                    /* bottomControlsMinHeightChanged= */ false,
                    /* requestNewFrame= */ mRequestNewFrame,
                    /* isVisibilityForced= */ false);
        }
    }

    /**
     * Verifies that when {@link TopControlType#TAB_SHARING_TOOLBAR} is added to the stacker, it
     * properly contributes its height to the browser's total top controls height (shifting web
     * content downwards without clipping) and settles at its proper vertical offset beneath the
     * primary URL toolbar according to {@code STACK_ORDER}.
     */
    @Test
    public void testTabSharingToolbar_StackingAndGeometry() {
        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer tabSharingToolbar = TestLayer.tabSharingToolbarLayer();
        TestLayer progressBar = TestLayer.progressBarLayer();

        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(tabSharingToolbar);
        mTopControlsStacker.addControl(progressBar);

        mTopControlsStacker.requestLayerUpdateSync(false);

        // TabStrip (50) + Toolbar (100) + TabSharingToolbar (48) = 198 total height.
        assertControlsHeight(198, 0);

        assertEquals(0, mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TABSTRIP));
        // Toolbar sits directly beneath TabStrip (height 50).
        assertEquals(50, mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TOOLBAR));
        // TabSharingToolbar sits beneath both TabStrip (50) and Toolbar (100) = 150 total offset.
        assertEquals(
                150,
                mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TAB_SHARING_TOOLBAR));
        // The progress bar now sits below the tab sharing toolbar (bottom-most), beneath
        // TabStrip (50) + Toolbar (100) + TabSharingToolbar (48) = 198 total offset.
        assertEquals(198, mTopControlsStacker.getHeightFromLayerToTop(TopControlType.PROGRESS_BAR));
    }

    @Test
    public void testTopScalp_StackingAndOrdering() {
        TestLayer topScalp = TestLayer.topScalpLayer();
        TestLayer statusIndicator = TestLayer.statusIndicatorLayer();
        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();

        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(statusIndicator);
        mTopControlsStacker.addControl(topScalp);

        mTopControlsStacker.requestLayerUpdateSync(false);

        // Top Scalp (24, minHeight) + Status Indicator (20, minHeight) + TabStrip (50) + Toolbar
        // (100) = 194, minHeight = 44.
        assertControlsHeight(194, 44);

        // Top Scalp is at the very top (index 0 in STACK_ORDER).
        assertEquals(0, mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TOP_SCALP));
        // Status Indicator is beneath Top Scalp (24).
        assertEquals(
                24, mTopControlsStacker.getHeightFromLayerToTop(TopControlType.STATUS_INDICATOR));
        // TabStrip is beneath Top Scalp (24) + Status Indicator (20) = 44.
        assertEquals(44, mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TABSTRIP));
        // Toolbar is beneath Top Scalp (24) + Status Indicator (20) + TabStrip (50) = 94.
        assertEquals(94, mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TOOLBAR));

        topScalp.assertOffset(0).assertAtResting(true);
        topScalp.assertHasNoOffsetTags();
        statusIndicator.assertOffset(24).assertAtResting(true);
        statusIndicator.assertHasNoOffsetTags();
        tabStrip.assertOffset(44).assertAtResting(true);
        toolbar.assertOffset(94).assertAtResting(true);

        assertTrue(mTopControlsStacker.isLayerAtTop(TopControlType.TOP_SCALP));
        assertFalse(mTopControlsStacker.isLayerAtTop(TopControlType.STATUS_INDICATOR));
        assertFalse(mTopControlsStacker.isLayerAtTop(TopControlType.TABSTRIP));
        assertFalse(mTopControlsStacker.isLayerAtTop(TopControlType.TOOLBAR));

        // When Top Scalp is hidden, Status Indicator becomes the top layer at offset 0.
        topScalp.mVisibility = TopControlVisibility.HIDDEN;
        mTopControlsStacker.requestLayerUpdateSync(false);
        assertControlsHeight(170, 20);
        assertFalse(mTopControlsStacker.isLayerAtTop(TopControlType.TOP_SCALP));
        assertTrue(mTopControlsStacker.isLayerAtTop(TopControlType.STATUS_INDICATOR));
        assertFalse(mTopControlsStacker.isLayerAtTop(TopControlType.TABSTRIP));
        assertFalse(mTopControlsStacker.isLayerAtTop(TopControlType.TOOLBAR));
        assertEquals(
                0, mTopControlsStacker.getHeightFromLayerToTop(TopControlType.STATUS_INDICATOR));
        assertEquals(20, mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TABSTRIP));
        assertEquals(70, mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TOOLBAR));
    }

    @Test
    public void testTopScalp_Scroll() {
        TestLayer topScalp = TestLayer.topScalpLayer();
        TestLayer tabStrip = TestLayer.tabStripLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();

        mTopControlsStacker.addControl(topScalp);
        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.addControl(toolbar);

        var simulator = new TestBrowserControlsOffsetHelper(0, 24);
        mTopControlsStacker.requestLayerUpdateSync(false);

        // Resting position: Top Scalp (24, minHeight) + TabStrip (50) + Toolbar (100) = 174.
        assertControlsHeight(174, 24);
        topScalp.assertOffset(0).assertAtResting(true);
        tabStrip.assertOffset(24).assertAtResting(true);
        toolbar.assertOffset(74).assertAtResting(true);

        // Scroll partially into TabStrip. Top Scalp stays pinned at 0.
        simulator.scrollBy(-20);
        topScalp.assertOffset(0).assertAtResting(false);
        tabStrip.assertOffset(4).assertAtResting(false);
        toolbar.assertOffset(54).assertAtResting(false);

        // Scroll until TabStrip (50) is fully scrolled under Top Scalp (24).
        simulator.scrollBy(-30);
        topScalp.assertOffset(0).assertAtResting(false);
        tabStrip.assertOffset(-26).assertAtResting(false);
        toolbar.assertOffset(24).assertAtResting(false);

        // Scroll until Toolbar (100) is also fully scrolled off (resting at minHeight = 24).
        simulator.scrollBy(-100);
        topScalp.assertOffset(0).assertAtResting(true);
        tabStrip.assertOffset(-26).assertAtResting(true);
        toolbar.assertOffset(-76).assertAtResting(true);

        // Scroll back to partially show Toolbar.
        simulator.scrollBy(80);
        topScalp.assertOffset(0).assertAtResting(false);
        tabStrip.assertOffset(-26).assertAtResting(false);
        toolbar.assertOffset(4).assertAtResting(false);

        // Scroll back to fully shown resting position.
        simulator.scrollBy(70);
        topScalp.assertOffset(0).assertAtResting(true);
        tabStrip.assertOffset(24).assertAtResting(true);
        toolbar.assertOffset(74).assertAtResting(true);
    }

    @Test
    public void testIsLayerAtTop() {
        Assert.assertFalse(mTopControlsStacker.isLayerAtTop(TopControlType.TAB_SHARING_TOOLBAR));
        mTopControlsStacker.addControl(TestLayer.toolbarLayer());
        Assert.assertTrue(mTopControlsStacker.isLayerAtTop(TopControlType.TOOLBAR));
    }

    @Test
    public void testLifecycleAndOffsetTagsInfo() {
        mTopControlsStacker.addControl(TestLayer.toolbarLayer());
        mTopControlsStacker.onTopControlsHeightChanged(100, 50);
        mTopControlsStacker.destroy();
    }

    @Test
    public void testLayerMetrics() {
        TestLayer toolbar = TestLayer.toolbarLayer();
        TestLayer tabStrip = TestLayer.tabStripLayer();
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.addControl(tabStrip);
        mTopControlsStacker.requestLayerUpdateSync(false);

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(HISTOGRAM_NUMBER_OF_VISIBLE_LAYERS, 2)
                        .expectIntRecord(HISTOGRAM_PERCENTAGE_MAX_HEIGHT, 19)
                        .expectIntRecord(HISTOGRAM_PERCENTAGE_MIN_HEIGHT, 0)
                        .build();

        mTopControlsStacker.notifyDidFinishNavigationInPrimaryMainFrame();
        histogramWatcher.assertExpected();

        TestLayer topScalp = TestLayer.topScalpLayer();
        mTopControlsStacker.addControl(topScalp);
        mTopControlsStacker.requestLayerUpdateSync(false);

        histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(HISTOGRAM_NUMBER_OF_VISIBLE_LAYERS, 3)
                        .expectIntRecord(HISTOGRAM_PERCENTAGE_MAX_HEIGHT, 22)
                        .expectIntRecord(HISTOGRAM_PERCENTAGE_MIN_HEIGHT, 3)
                        .build();

        mTopControlsStacker.notifyDidFinishNavigationInPrimaryMainFrame();
        histogramWatcher.assertExpected();

        tabStrip.mVisibility = TopControlVisibility.HIDDEN;
        mTopControlsStacker.requestLayerUpdateSync(false);

        histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(HISTOGRAM_NUMBER_OF_VISIBLE_LAYERS, 2)
                        .expectIntRecord(HISTOGRAM_PERCENTAGE_MAX_HEIGHT, 16)
                        .expectIntRecord(HISTOGRAM_PERCENTAGE_MIN_HEIGHT, 3)
                        .build();

        mTopControlsStacker.notifyDidFinishNavigationInPrimaryMainFrame();
        histogramWatcher.assertExpected();
    }

    @Test
    public void testRequestLayerUpdateSync_ReentrancyGuardCoalescesViaPost() {
        final int[] reentrantCalls = new int[1];
        TestLayer reentrantLayer =
                new TestLayer(
                        "TOOLBAR",
                        TopControlType.TOOLBAR,
                        TopControlVisibility.VISIBLE,
                        ScrollBehavior.DEFAULT_SCROLLABLE,
                        /* contributesToTotalHeight= */ true,
                        100) {
                    @Override
                    public void onBrowserControlsOffsetUpdate(
                            int layerYOffset, boolean reachRestingPosition) {
                        super.onBrowserControlsOffsetUpdate(layerYOffset, reachRestingPosition);
                        if (reentrantCalls[0] == 0) {
                            reentrantCalls[0]++;
                            mTopControlsStacker.requestLayerUpdateSync(true);
                        }
                    }
                };
        mTopControlsStacker.addControl(reentrantLayer);
        reset(mBrowserControlsSizer);
        doReturn(true).when(mBrowserControlsSizer).offsetOverridden();

        mTopControlsStacker.requestLayerUpdateSync(false);
        verify(mBrowserControlsSizer, times(1)).setTopControlsHeight(100, 0);

        RobolectricUtil.runAllBackgroundAndUi();
        verify(mBrowserControlsSizer, times(2)).setTopControlsHeight(100, 0);
    }

    @Test
    public void testMidScrollTransitionToNeverScrollable_DoesNotLeaveControlsStuckHidden() {
        TestLayer topScalp =
                new TestLayer(
                        "TOP_SCALP",
                        TopControlType.TOP_SCALP,
                        TopControlVisibility.VISIBLE,
                        ScrollBehavior.DEFAULT_SCROLLABLE,
                        /* contributesToTotalHeight= */ true,
                        24);
        TestLayer toolbar = TestLayer.toolbarLayer();
        mTopControlsStacker.addControl(topScalp);
        mTopControlsStacker.addControl(toolbar);

        var simulator = new TestBrowserControlsOffsetHelper(0, 0);
        mTopControlsStacker.requestLayerUpdateSync(false);
        assertControlsHeight(124, 0);

        // Scroll mid-way so both scrollable layers are partially scrolled off.
        simulator.scrollBy(-60);
        topScalp.assertOffset(-24);
        toolbar.assertOffset(-36);

        // Transition TOP_SCALP to NEVER_SCROLLABLE mid-scroll (e.g. StatusIndicator visible).
        mTopControlsStacker.removeControl(topScalp);
        TestLayer opaqueTopScalp = TestLayer.topScalpLayer();
        mTopControlsStacker.addControl(opaqueTopScalp);
        mTopControlsStacker.requestLayerUpdateSync(true);

        assertControlsHeight(124, 24);
        // Settle offsets at resting shown state (topOffset = 0, minHeightOffset = 24).
        mTopControlsStacker.onControlsOffsetChanged(
                /* topOffset= */ 0,
                /* topControlsMinHeightOffset= */ 24,
                /* topControlsMinHeightChanged= */ true,
                /* bottomOffset= */ 0,
                /* bottomControlsMinHeightOffset= */ 0,
                /* bottomControlsMinHeightChanged= */ false,
                /* requestNewFrame= */ true,
                /* isVisibilityForced= */ false);
        opaqueTopScalp.assertOffset(0).assertAtResting(true);
        toolbar.assertOffset(24).assertAtResting(true);
    }

    @Test
    public void testTopScalp_OffsetTagRestoredOnScrollBehaviorAndVisibilityChange() {
        BrowserControlsOffsetTagsInfo offsetTagsInfo = new BrowserControlsOffsetTagsInfo();
        mTopControlsStacker.onOffsetTagsInfoChanged(
                new BrowserControlsOffsetTagsInfo(),
                offsetTagsInfo,
                BrowserControlsState.BOTH,
                false);

        TestLayer topScalp = TestLayer.topScalpLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();
        mTopControlsStacker.addControl(topScalp);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(124, 24);
        topScalp.assertHasNoOffsetTags();
        toolbar.assertHasOffsetTags(offsetTagsInfo);

        // Move toolbar to bottom (HIDDEN in top stacker) and allow TOP_SCALP to scroll.
        topScalp.mScrollBehavior = ScrollBehavior.DEFAULT_SCROLLABLE;
        toolbar.mVisibility = TopControlVisibility.HIDDEN;
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(24, 0);
        topScalp.assertHasOffsetTags(offsetTagsInfo);

        // Hide TOP_SCALP while scrollable, then show it again.
        topScalp.mVisibility = TopControlVisibility.HIDDEN;
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(0, 0);

        topScalp.mVisibility = TopControlVisibility.VISIBLE;
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(24, 0);
        topScalp.assertHasOffsetTags(offsetTagsInfo);

        // Move toolbar back to top (VISIBLE) and pin TOP_SCALP again.
        topScalp.mScrollBehavior = ScrollBehavior.NEVER_SCROLLABLE;
        toolbar.mVisibility = TopControlVisibility.VISIBLE;
        mTopControlsStacker.requestLayerUpdateSync(false);

        assertControlsHeight(124, 24);
        topScalp.assertHasNoOffsetTags();
        toolbar.assertHasOffsetTags(offsetTagsInfo);
    }

    @Test
    public void testUpdateLayerVisibilitiesAndSizes() {
        TestLayer topScalp = TestLayer.topScalpLayer();
        TestLayer toolbar = TestLayer.toolbarLayer();
        mTopControlsStacker.addControl(topScalp);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);
        assertControlsHeight(124, 24);
        topScalp.assertOffset(0);
        toolbar.assertOffset(24);
        reset(mBrowserControlsSizer);

        // Hide toolbar and make TOP_SCALP scrollable; updateLayerVisibilitiesAndSizes() should
        // update visible heights without mutating BrowserControlsSizer or layer y-offsets until
        // requestLayerUpdateSync() commits the update.
        topScalp.mScrollBehavior = ScrollBehavior.DEFAULT_SCROLLABLE;
        toolbar.mVisibility = TopControlVisibility.HIDDEN;
        mTopControlsStacker.updateLayerVisibilitiesAndSizes();

        assertEquals(24, mTopControlsStacker.getVisibleTopControlsTotalHeight());
        assertEquals(0, mTopControlsStacker.getVisibleTopControlsMinHeight());
        toolbar.assertOffset(24);
        verify(mBrowserControlsSizer, never()).setTopControlsHeight(anyInt(), anyInt());

        mTopControlsStacker.requestLayerUpdateSync(false);
        assertControlsHeight(24, 0);
        topScalp.assertOffset(0);
        toolbar.assertOffset(-100);
    }

    @Test
    public void testDestroy_IsIdempotentAndSuppressesUpdates() {
        mTopControlsStacker.addControl(TestLayer.tabStripLayer());
        mTopControlsStacker.addControl(TestLayer.toolbarLayer());
        assertTrue(mVisibilityDelegate.hasObservers());

        // Queue a posted update before destroy() to verify destroy() cancels pending work.
        mTopControlsStacker.requestLayerUpdatePost(false);
        reset(mBrowserControlsSizer);

        // Destroy twice to verify idempotency, since ChromeActivity.onDestroy() destroys
        // TopControlsStacker before RootUiCoordinator.onDestroy() also calls destroy().
        mTopControlsStacker.destroy();
        mTopControlsStacker.destroy();
        assertFalse(mVisibilityDelegate.hasObservers());
        verify(mBrowserControlsSizer, times(1)).removeObserver(mTopControlsStacker);

        // Flush any pre-destroy callbacks to confirm destroy() cancelled the pending post above.
        RobolectricUtil.runAllBackgroundAndUi();

        // Later teardown in RootUiCoordinator.onDestroy() (e.g. TopControlsLockCoordinator) can
        // still request updates after ChromeActivity.onDestroy() destroys TopControlsStacker.
        // Exercise both sync and posted entry points to verify post-destroy requests are ignored.
        mTopControlsStacker.requestLayerUpdateSync(false);
        mTopControlsStacker.requestLayerUpdatePost(false);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mBrowserControlsSizer, never()).setTopControlsHeight(anyInt(), anyInt());
    }

    @Test
    public void testAnimatedPositionSwitch_ScrollableTopScalpStaysPinnedAtZero() {
        doReturn(false).when(mBrowserControlsSizer).offsetOverridden();
        BrowserControlsOffsetTagsInfo offsetTagsInfo = new BrowserControlsOffsetTagsInfo();
        mTopControlsStacker.onOffsetTagsInfoChanged(
                new BrowserControlsOffsetTagsInfo(),
                offsetTagsInfo,
                BrowserControlsState.BOTH,
                false);

        // Start on a viewport-fit=cover page with toolbar at BOTTOM: scrollable TOP_SCALP (24px)
        // is visible at yOffset=0 and TOOLBAR (100px) is HIDDEN.
        TestLayer topScalp = TestLayer.topScalpLayer();
        topScalp.mScrollBehavior = ScrollBehavior.DEFAULT_SCROLLABLE;
        TestLayer toolbar = TestLayer.toolbarLayer();
        toolbar.mVisibility = TopControlVisibility.HIDDEN;
        mTopControlsStacker.addControl(topScalp);
        mTopControlsStacker.addControl(toolbar);
        mTopControlsStacker.requestLayerUpdateSync(false);
        topScalp.assertOffset(0);
        topScalp.assertHasOffsetTags(offsetTagsInfo);

        // Simulate ToolbarPositionController animated switch BOTTOM -> TOP (24 -> 124, initial
        // topControlOffset = -100): TOP_SCALP must drop its OffsetTag and stay clamped at 0 while
        // TOOLBAR starts tucked behind TOP_SCALP (-76) and slides down to 24.
        toolbar.mVisibility = TopControlVisibility.VISIBLE;
        mTopControlsStacker.updateLayerVisibilitiesAndSizes();
        doReturn(-100).when(mBrowserControlsSizer).getTopControlOffset();
        mTopControlsStacker.onTopControlsHeightAnimationStarted();
        mTopControlsStacker.requestLayerUpdateSync(false);

        topScalp.assertHasNoOffsetTags();
        toolbar.assertHasNoOffsetTags();
        topScalp.assertOffset(0);
        toolbar.assertOffset(-76);

        // Mid-animation frame (topOffset = -40): TOP_SCALP stays at 0, TOOLBAR slides to -16.
        mTopControlsStacker.onControlsOffsetChanged(-40, 0, false, 0, 0, false, false, false);
        topScalp.assertOffset(0);
        toolbar.assertOffset(-16);

        // End of animation (topOffset = 0): both layers settle at resting offsets and regain tags.
        doReturn(0).when(mBrowserControlsSizer).getTopControlOffset();
        mTopControlsStacker.onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);
        mTopControlsStacker.onTopControlsHeightAnimationEnded();
        topScalp.assertOffset(0);
        toolbar.assertOffset(24);
        topScalp.assertHasOffsetTags(offsetTagsInfo);
        toolbar.assertHasOffsetTags(offsetTagsInfo);

        // Reverse animated switch TOP -> BOTTOM (124 -> 24, renderer shrinks from +100 -> 0):
        // TOP_SCALP must stay clamped at 0 rather than floating down to +100.
        toolbar.mVisibility = TopControlVisibility.HIDDEN;
        mTopControlsStacker.updateLayerVisibilitiesAndSizes();
        mTopControlsStacker.onTopControlsHeightAnimationStarted();
        mTopControlsStacker.requestLayerUpdateSync(false);
        mTopControlsStacker.onControlsOffsetChanged(100, 0, false, 0, 0, false, false, false);
        topScalp.assertHasNoOffsetTags();
        topScalp.assertOffset(0);

        mTopControlsStacker.onControlsOffsetChanged(0, 0, false, 0, 0, false, false, false);
        mTopControlsStacker.onTopControlsHeightAnimationEnded();
        topScalp.assertOffset(0);
        topScalp.assertHasOffsetTags(offsetTagsInfo);
    }
}
