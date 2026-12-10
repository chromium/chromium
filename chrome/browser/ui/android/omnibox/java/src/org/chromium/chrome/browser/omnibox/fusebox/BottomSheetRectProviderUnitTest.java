// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.fusebox;

import static org.junit.Assert.assertEquals;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.graphics.Rect;
import android.view.View;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.widget.RectProvider;

/** Unit tests for {@link BottomSheetRectProvider}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BottomSheetRectProviderUnitTest {
    private static final int INITIAL_WIDTH = 400;
    private static final int INITIAL_HEIGHT = 800;
    private static final int WIDE_WIDTH = 1000;
    private static final int WIDE_HEIGHT = 900;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private RectProvider.Observer mObserver;

    private Activity mActivity;
    private View mRootView;
    private BottomSheetRectProvider mProvider;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(TestActivity.class).setup().get();
        mRootView = new View(mActivity);
        mRootView.layout(0, 0, INITIAL_WIDTH, INITIAL_HEIGHT);
        mProvider = new BottomSheetRectProvider(mRootView);
        mProvider.startObserving(mObserver);
    }

    @Test
    public void testConstructor_anchorsToBottom() {
        assertEquals(
                new Rect(0, INITIAL_HEIGHT, INITIAL_WIDTH, INITIAL_HEIGHT), mProvider.getRect());
    }

    @Test
    public void testOnLayoutChange_tracksRootViewResize() {
        mRootView.layout(0, 0, WIDE_WIDTH, WIDE_HEIGHT);
        // Update is deferred until after the layout pass finishes.
        verify(mObserver, never()).onRectChanged();

        ShadowLooper.idleMainLooper();
        assertRectIsCenteredAndConstrained(mProvider.getRect(), WIDE_WIDTH, WIDE_HEIGHT);
        verify(mObserver).onRectChanged();
    }

    @Test
    public void testOnLayoutChange_sameSize_skipsUpdate() {
        mRootView.layout(10, 10, 10 + INITIAL_WIDTH, 10 + INITIAL_HEIGHT);
        ShadowLooper.idleMainLooper();

        verify(mObserver, never()).onRectChanged();
    }

    @Test
    public void testDestroy_removesListener() {
        Rect initialRect = new Rect(mProvider.getRect());
        mProvider.destroy();

        mRootView.layout(0, 0, WIDE_WIDTH, WIDE_HEIGHT);
        ShadowLooper.idleMainLooper();

        assertEquals(initialRect, mProvider.getRect());
        verify(mObserver, never()).onRectChanged();
    }

    @Test
    public void testUpdateRect_constrainsMaxWidth() {
        mRootView.layout(0, 0, WIDE_WIDTH, WIDE_HEIGHT);
        BottomSheetRectProvider provider = new BottomSheetRectProvider(mRootView);

        assertRectIsCenteredAndConstrained(provider.getRect(), WIDE_WIDTH, WIDE_HEIGHT);
        provider.destroy();
    }

    private void assertRectIsCenteredAndConstrained(Rect rect, int windowWidth, int windowHeight) {
        int expectedMaxWidthPx =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.fusebox_bottom_sheet_max_width);

        assertEquals("Top should equal window height", windowHeight, rect.top);
        assertEquals("Bottom should equal window height", windowHeight, rect.bottom);
        assertEquals("Width should be constrained to max width", expectedMaxWidthPx, rect.width());
        int centerX = windowWidth / 2;
        int halfWidth = expectedMaxWidthPx / 2;
        assertEquals("Left should be centered", centerX - halfWidth, rect.left);
        assertEquals("Right should be centered", centerX + halfWidth, rect.right);
    }
}
