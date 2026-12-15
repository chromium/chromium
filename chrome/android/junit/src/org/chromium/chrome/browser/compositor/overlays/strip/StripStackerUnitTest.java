// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static org.hamcrest.MatcherAssert.assertThat;
import static org.hamcrest.Matchers.is;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.compositor.layouts.components.CompositorButton;
import org.chromium.ui.base.LocalizationUtils;

/** Tests for {@link StripStacker}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(qualifiers = "sw600dp")
public class StripStackerUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private static final float TAB_WIDTH = 25;
    private static final float TAB_WEIGHT = 1;
    private static final float TAB_OVERLAP = 5;
    private static final float STRIP_LEFT_MARGIN = 2;
    private static final float STRIP_RIGHT_MARGIN = 2;
    private static final float STRIP_WIDTH = 200;
    private static final float BUTTON_WIDTH = 10;

    private final StripStacker mTarget = new TestStacker();

    @Mock private StripLayoutTab mTab1;
    @Mock private StripLayoutTab mTab2;
    @Mock private StripLayoutTab mTab3;
    @Mock private StripLayoutTab mTab4;
    @Mock private StripLayoutTab mTab5;
    private StripLayoutTab[] mInput;

    @Mock private CompositorButton mNewTabButton;

    @Before
    public void setup() {
        mInput = new StripLayoutTab[] {mTab1, mTab2, mTab3, mTab4, mTab5};
    }

    private void setupLtrTabs() {
        float x = 0;
        for (StripLayoutTab tab : mInput) {
            when(tab.getWidth()).thenReturn(TAB_WIDTH);
            when(tab.getWidthWeight()).thenReturn(TAB_WEIGHT);
            when(tab.getDrawX()).thenReturn(x);
            x += TAB_WIDTH;
        }
    }

    @Test
    public void testComputeNewTabButtonIdealX() {
        setupLtrTabs();
        float result =
                mTarget.computeNewTabButtonIdealX(
                        mInput,
                        TAB_OVERLAP,
                        STRIP_LEFT_MARGIN,
                        STRIP_RIGHT_MARGIN,
                        STRIP_WIDTH,
                        BUTTON_WIDTH,
                        /* tabStripFull= */ false);
        assertThat("New Tab button offset does not match", result, is(121f));
    }

    @Test
    public void testComputeNewTabButtonIdealXRtl() {
        LocalizationUtils.setRtlForTesting(true);
        float expectedRes = 3f;
        // Update drawX for RTL = ((mInput.length -1 ) * TAB_WIDTH) + BUTTON_WIDTH +
        // expectedRes = 4*25 + 10 + 3
        float drawX = 113f;
        for (StripLayoutTab tab : mInput) {
            when(tab.getDrawX()).thenReturn(drawX);
            drawX -= TAB_WIDTH;
        }
        float result =
                mTarget.computeNewTabButtonIdealX(
                        mInput,
                        TAB_OVERLAP,
                        STRIP_LEFT_MARGIN,
                        STRIP_RIGHT_MARGIN,
                        STRIP_WIDTH,
                        BUTTON_WIDTH,
                        /* tabStripFull= */ true);
        assertThat("New Tab button offset does not match", result, is(expectedRes));
    }

    @Test
    public void testPushDrawPropertiesToButtons() {
        setupLtrTabs();
        float offsetX = 20;
        when(mNewTabButton.getOffsetX()).thenReturn(offsetX);
        mTarget.pushDrawPropertiesToButtons(
                mNewTabButton,
                mInput,
                STRIP_LEFT_MARGIN,
                STRIP_RIGHT_MARGIN,
                STRIP_WIDTH,
                BUTTON_WIDTH,
                /* tabStripFull= */ false);

        // drawX = idealX(121) + offsetX(20) = 141
        verify(mNewTabButton).setVisible(true);
        verify(mNewTabButton).setDrawX(141);
    }

    static class TestStacker extends StripStacker {

        @Override
        public void pushDrawPropertiesToViews(
                StripLayoutView[] indexOrderedViews,
                float visibleLeftBound,
                float visibleRightBound) {}
    }
}
