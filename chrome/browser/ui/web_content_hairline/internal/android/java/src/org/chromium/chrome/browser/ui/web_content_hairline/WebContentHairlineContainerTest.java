// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.web_content_hairline;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.graphics.Rect;
import android.view.Gravity;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.FrameLayout.LayoutParams;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.ui.web_content_hairline.WebContentPaneFrameSpec.OutlineStyle;
import org.chromium.ui.base.TestActivity;

import java.util.Collections;
import java.util.List;

/** Unit tests for {@link WebContentHairlineContainer}. */
@RunWith(BaseRobolectricTestRunner.class)
public class WebContentHairlineContainerTest {

    private WebContentHairlineContainer mContainer;

    @Before
    public void setUp() {
        TestActivity activity = Robolectric.buildActivity(TestActivity.class).setup().get();
        activity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mContainer =
                (WebContentHairlineContainer)
                        LayoutInflater.from(activity)
                                .inflate(R.layout.web_content_hairline_container, /* root= */ null);
    }

    @Test
    public void testSetPaneFramesUpdatesAndReusesViews() {
        assertEquals(0, mContainer.getChildCount());
        WebContentPaneFrameSpec singleSpec =
                WebContentPaneFrameSpec.forSinglePane(
                        /* drawTopEdge= */ true,
                        /* drawLeftEdge= */ true,
                        /* drawRightEdge= */ false,
                        /* topLeftRadiusPx= */ 8f,
                        /* topRightRadiusPx= */ 0f,
                        /* bottomLeftRadiusPx= */ 0f,
                        /* useRailSurfaceForBottomLeft= */ false);
        mContainer.setPaneFrames(List.of(singleSpec));

        assertEquals(1, mContainer.getFrameViewsForTesting().size());
        WebContentPaneFrameView view0 = mContainer.getFrameViewsForTesting().get(0);
        assertEquals(singleSpec, view0.getSpecForTesting());
        assertFrameLayoutParams(view0, LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT, 0, 0);

        // Growing to 2 split panes reuses view0 and adds view1 with physical margins.
        WebContentPaneFrameSpec pane0 = splitSpec(0, 12, 400, 612, OutlineStyle.SPLIT_ACTIVE);
        WebContentPaneFrameSpec pane1 = splitSpec(412, 24, 812, 624, OutlineStyle.SPLIT_INACTIVE);
        mContainer.setPaneFrames(List.of(pane0, pane1));

        assertEquals(2, mContainer.getFrameViewsForTesting().size());
        assertSame(view0, mContainer.getFrameViewsForTesting().get(0));
        WebContentPaneFrameView view1 = mContainer.getFrameViewsForTesting().get(1);
        assertEquals(pane0, view0.getSpecForTesting());
        assertEquals(pane1, view1.getSpecForTesting());
        assertFrameLayoutParams(view0, 400, 600, 0, 12);
        assertFrameLayoutParams(view1, 400, 600, 412, 24);

        // Shrinking 2 -> 1 reuses view0 and removes view1.
        mContainer.setPaneFrames(List.of(singleSpec));
        assertEquals(1, mContainer.getFrameViewsForTesting().size());
        assertSame(view0, mContainer.getFrameViewsForTesting().get(0));
        assertFrameLayoutParams(view0, LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT, 0, 0);

        // Shrinking to empty removes all frame views.
        mContainer.setPaneFrames(Collections.emptyList());
        assertTrue(mContainer.getFrameViewsForTesting().isEmpty());
    }

    @Test
    public void testSetPaneFramesSkipsLayoutWhenParamsUnchanged() {
        mContainer.setPaneFrames(List.of(splitSpec(10, 20, 310, 420, OutlineStyle.SPLIT_ACTIVE)));
        WebContentPaneFrameView view0 = mContainer.getFrameViewsForTesting().get(0);
        mContainer.layout(0, 0, 800, 600);
        assertFalse(view0.isLayoutRequested());

        // Style-only update with identical bounds skips setLayoutParams.
        mContainer.setPaneFrames(
                List.of(splitSpec(10, 20, 310, 420, OutlineStyle.SPLIT_HIGHLIGHTED)));
        assertFalse(view0.isLayoutRequested());

        // Bounds change updates LayoutParams and requests layout.
        mContainer.setPaneFrames(
                List.of(splitSpec(15, 25, 315, 425, OutlineStyle.SPLIT_HIGHLIGHTED)));
        assertTrue(view0.isLayoutRequested());
        assertFrameLayoutParams(view0, 300, 400, 15, 25);
    }

    @Test
    public void testSetIncognitoStatePropagatesToFrameViews() {
        WebContentPaneFrameSpec pane0 = splitSpec(0, 0, 200, 300, OutlineStyle.SPLIT_ACTIVE);
        WebContentPaneFrameSpec pane1 = splitSpec(210, 0, 410, 300, OutlineStyle.SPLIT_INACTIVE);

        mContainer.setPaneFrames(List.of(pane0));
        WebContentPaneFrameView view0 = mContainer.getFrameViewsForTesting().get(0);
        int normalSurfaceColor = view0.getSurfaceMaskColorForTesting();

        mContainer.setIncognitoState(/* isIncognito= */ true);
        int incognitoSurfaceColor = view0.getSurfaceMaskColorForTesting();
        assertNotEquals(normalSurfaceColor, incognitoSurfaceColor);

        // Newly added views inherit current Incognito state.
        mContainer.setPaneFrames(List.of(pane0, pane1));
        WebContentPaneFrameView view1 = mContainer.getFrameViewsForTesting().get(1);
        assertEquals(incognitoSurfaceColor, view1.getSurfaceMaskColorForTesting());

        // Switching back updates all hosted views.
        mContainer.setIncognitoState(/* isIncognito= */ false);
        assertEquals(normalSurfaceColor, view0.getSurfaceMaskColorForTesting());
        assertEquals(normalSurfaceColor, view1.getSurfaceMaskColorForTesting());
    }

    private static void assertFrameLayoutParams(
            WebContentPaneFrameView view, int width, int height, int leftMargin, int topMargin) {
        assertEquals(View.VISIBLE, view.getVisibility());
        LayoutParams lp = (LayoutParams) view.getLayoutParams();
        assertEquals(width, lp.width);
        assertEquals(height, lp.height);
        assertEquals(leftMargin, lp.leftMargin);
        assertEquals(topMargin, lp.topMargin);
        assertEquals(Gravity.TOP | Gravity.LEFT, lp.gravity);
    }

    private static WebContentPaneFrameSpec splitSpec(
            int left, int top, int right, int bottom, @OutlineStyle int style) {
        return WebContentPaneFrameSpec.forSplitPane(
                new Rect(left, top, right, bottom), /* cornerRadiusPx= */ 8f, style);
    }
}
