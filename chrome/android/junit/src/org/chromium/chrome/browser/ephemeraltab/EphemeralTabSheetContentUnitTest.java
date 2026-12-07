// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ephemeraltab;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.View;
import android.view.View.MeasureSpec;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.components.thinwebview.ThinWebView;
import org.chromium.components.thinwebview.ThinWebViewFactory;
import org.chromium.ui.base.IntentRequestTracker;

/** Unit tests for {@link EphemeralTabSheetContent}. */
@RunWith(BaseRobolectricTestRunner.class)
public class EphemeralTabSheetContentUnitTest {
    private static final int SHEET_WIDTH = 500;
    private static final int TOOLBAR_HEIGHT = 100;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ThinWebView mThinWebView;
    @Mock private IntentRequestTracker mIntentRequestTracker;

    private Activity mActivity;
    private View mThinWebViewContent;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mThinWebViewContent = new View(mActivity);
        when(mThinWebView.getView()).thenReturn(mThinWebViewContent);
        ThinWebViewFactory.setInstanceForTesting(mThinWebView);
    }

    private EphemeralTabSheetContent createSheetContent(int maxViewHeight) {
        EphemeralTabSheetContent content =
                new EphemeralTabSheetContent(
                        mActivity,
                        /* openNewTabCallback= */ () -> {},
                        /* toolbarClickCallback= */ () -> {},
                        /* closeButtonCallback= */ () -> {},
                        maxViewHeight,
                        mIntentRequestTracker,
                        /* onToolbarCreatedCallback= */ toolbarView -> {},
                        /* contextMenuPopulatorFactory= */ null);
        View toolbarView = content.getToolbarView();
        assertNotNull(toolbarView);
        toolbarView.layout(0, 0, SHEET_WIDTH, TOOLBAR_HEIGHT);
        return content;
    }

    private static void measureSheetContent(View contentView, int height, int heightMode) {
        contentView.measure(
                MeasureSpec.makeMeasureSpec(SHEET_WIDTH, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(height, heightMode));
    }

    @Test
    public void testShowHandlebar() {
        EphemeralTabSheetContent content = createSheetContent(/* maxViewHeight= */ 1000);
        assertTrue(content.showHandlebar());
    }

    @Test
    public void testUpdateContentHeight_updatesMeasuredHeight() {
        EphemeralTabSheetContent content = createSheetContent(/* maxViewHeight= */ 0);
        View contentView = content.getContentView();

        measureSheetContent(contentView, 1000, MeasureSpec.AT_MOST);
        assertEquals(0, contentView.getMeasuredHeight());

        content.updateContentHeight(1000);
        measureSheetContent(contentView, 1000, MeasureSpec.AT_MOST);
        int paddingTop = contentView.getPaddingTop();
        assertTrue(paddingTop > 0);
        assertEquals(900, contentView.getMeasuredHeight());
        assertEquals(900 - paddingTop, mThinWebViewContent.getMeasuredHeight());

        content.updateContentHeight(600);
        measureSheetContent(contentView, 1000, MeasureSpec.AT_MOST);
        assertEquals(540, contentView.getMeasuredHeight());
        assertEquals(540 - paddingTop, mThinWebViewContent.getMeasuredHeight());

        // Zero height updates are ignored.
        content.updateContentHeight(0);
        measureSheetContent(contentView, 1000, MeasureSpec.AT_MOST);
        assertEquals(540, contentView.getMeasuredHeight());
    }

    @Test
    public void testOnMeasure_clampsToParentBoundAndUsesDesiredWhenUnspecified() {
        EphemeralTabSheetContent content = createSheetContent(/* maxViewHeight= */ 1000);
        View contentView = content.getContentView();
        content.updateContentHeight(1000);
        int paddingTop = contentView.getPaddingTop();
        assertTrue(paddingTop > 0);

        measureSheetContent(contentView, 500, MeasureSpec.AT_MOST);
        assertEquals(500, contentView.getMeasuredHeight());
        assertEquals(500 - paddingTop, mThinWebViewContent.getMeasuredHeight());

        // BottomSheetView's MATCH_PARENT content container passes EXACTLY during phone layout.
        measureSheetContent(contentView, 1000, MeasureSpec.EXACTLY);
        assertEquals(900, contentView.getMeasuredHeight());
        assertEquals(900 - paddingTop, mThinWebViewContent.getMeasuredHeight());

        measureSheetContent(contentView, 0, MeasureSpec.UNSPECIFIED);
        assertEquals(900, contentView.getMeasuredHeight());
        assertEquals(900 - paddingTop, mThinWebViewContent.getMeasuredHeight());
    }
}
