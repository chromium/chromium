// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.robolectric;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;

import android.view.MotionEvent;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.android_webview.AwTopInsetsController;
import org.chromium.base.test.BaseRobolectricTestRunner;

/** Tests for {@link AwTopInsetsController}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AwTopInsetsControllerTest {
    private static final int MAX_INSET = 100;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private AwTopInsetsController.Delegate mDelegate;

    private AwTopInsetsController mController;

    @Before
    public void setUp() {
        mController = new AwTopInsetsController(mDelegate);
    }

    private void motion(int action) {
        MotionEvent event = MotionEvent.obtain(0, 0, action, 0, 0, 0);
        mController.onMotionEvent(event);
        event.recycle();
    }

    private void showBarAndClear() {
        mController.setInsets(MAX_INSET, MAX_INSET);
        clearInvocations(mDelegate);
    }

    @Test
    public void testNoBarByDefault() {
        assertEquals(0, mController.getTopControlsHeight());
        assertEquals(0, mController.getVisualInset());
        assertFalse(mController.controlsResizeView());

        mController.setInsets(0, 0);
        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void testLayoutShowsBar() {
        mController.setInsets(MAX_INSET, MAX_INSET);

        assertEquals(MAX_INSET, mController.getTopControlsHeight());
        assertEquals(MAX_INSET, mController.getVisualInset());
        assertTrue(mController.controlsResizeView());
        verify(mDelegate).onTopInsetsLayoutChanged();
        verify(mDelegate).setTopVisualInset(MAX_INSET);
        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void testNegativeInsetsThrow() {
        assertThrows(IllegalArgumentException.class, () -> mController.setInsets(-1, 0));
        assertThrows(IllegalArgumentException.class, () -> mController.setInsets(0, -1));
    }

    @Test
    public void testSameInsetsDoNothing() {
        showBarAndClear();

        mController.setInsets(MAX_INSET, MAX_INSET);

        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void testInsetWithoutLayoutInsetDoesNothing() {
        mController.setInsets(50, 0);

        assertEquals(0, mController.getVisualInset());
        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void testLayoutInsetCanComeBeforeTheBar() {
        mController.setInsets(0, MAX_INSET);

        assertEquals(MAX_INSET, mController.getTopControlsHeight());
        assertEquals(0, mController.getVisualInset());
        assertTrue(mController.controlsResizeView());
        verify(mDelegate).onTopInsetsLayoutChanged();
        verifyNoMoreInteractions(mDelegate);

        mController.setInsets(40, MAX_INSET);
        mController.setInsets(MAX_INSET, MAX_INSET);
        verify(mDelegate).setTopVisualInset(40);
        verify(mDelegate).setTopVisualInset(MAX_INSET);
        verify(mDelegate, times(1)).onTopInsetsLayoutChanged();
    }

    @Test
    public void testInsetIsClampedToFullHeight() {
        showBarAndClear();

        mController.setInsets(MAX_INSET + 50, MAX_INSET);
        assertEquals(MAX_INSET, mController.getVisualInset());
        verifyNoMoreInteractions(mDelegate);

        mController.setInsets(MAX_INSET, 60);
        assertEquals(60, mController.getTopControlsHeight());
        assertEquals(60, mController.getVisualInset());
        verify(mDelegate).onTopInsetsLayoutChanged();
        verify(mDelegate).setTopVisualInset(60);
    }

    @Test
    public void testMovingBarDoesNotLayOut() {
        showBarAndClear();

        mController.setInsets(60, MAX_INSET);
        mController.setInsets(20, MAX_INSET);
        mController.setInsets(0, MAX_INSET);

        verify(mDelegate).setTopVisualInset(60);
        verify(mDelegate).setTopVisualInset(20);
        verify(mDelegate).setTopVisualInset(0);
        verifyNoMoreInteractions(mDelegate);
        assertEquals(0, mController.getVisualInset());
        assertEquals(MAX_INSET, mController.getTopControlsHeight());
        assertTrue(mController.controlsResizeView());
    }

    @Test
    public void testLayoutForHiddenBarKeepsFullHeight() {
        showBarAndClear();
        mController.setInsets(0, MAX_INSET);
        clearInvocations(mDelegate);

        mController.setInsets(0, 0);
        verify(mDelegate).onTopInsetsLayoutChanged();
        verifyNoMoreInteractions(mDelegate);
        assertFalse(mController.controlsResizeView());
        assertEquals(MAX_INSET, mController.getTopControlsHeight());

        clearInvocations(mDelegate);
        mController.setInsets(40, 0);
        mController.setInsets(MAX_INSET, 0);
        verify(mDelegate).setTopVisualInset(40);
        verify(mDelegate).setTopVisualInset(MAX_INSET);
        verify(mDelegate, never()).onTopInsetsLayoutChanged();
        assertFalse(mController.controlsResizeView());

        clearInvocations(mDelegate);
        mController.setInsets(MAX_INSET, MAX_INSET);
        verify(mDelegate).onTopInsetsLayoutChanged();
        verifyNoMoreInteractions(mDelegate);
        assertTrue(mController.controlsResizeView());
    }

    @Test
    public void testBothInsetsCanChangeInOneCall() {
        showBarAndClear();

        mController.setInsets(40, 0);

        assertEquals(40, mController.getVisualInset());
        assertFalse(mController.controlsResizeView());
        assertEquals(MAX_INSET, mController.getTopControlsHeight());
        verify(mDelegate).onTopInsetsLayoutChanged();
        verify(mDelegate).setTopVisualInset(40);
        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void testLayoutPartWayBecomesFullHeight() {
        showBarAndClear();
        mController.setInsets(60, MAX_INSET);
        clearInvocations(mDelegate);

        mController.setInsets(60, 60);
        assertEquals(60, mController.getTopControlsHeight());
        assertEquals(60, mController.getVisualInset());
        assertTrue(mController.controlsResizeView());
        verify(mDelegate).onTopInsetsLayoutChanged();
        verifyNoMoreInteractions(mDelegate);

        mController.setInsets(30, 60);
        assertEquals(30, mController.getVisualInset());
        verify(mDelegate).setTopVisualInset(30);

        clearInvocations(mDelegate);
        mController.setInsets(MAX_INSET, 60);
        assertEquals(60, mController.getVisualInset());
        verify(mDelegate).setTopVisualInset(60);
        verify(mDelegate, never()).onTopInsetsLayoutChanged();

        clearInvocations(mDelegate);
        mController.setInsets(MAX_INSET, MAX_INSET);
        assertEquals(MAX_INSET, mController.getTopControlsHeight());
        assertEquals(MAX_INSET, mController.getVisualInset());
        verify(mDelegate).onTopInsetsLayoutChanged();
        verify(mDelegate).setTopVisualInset(MAX_INSET);
    }

    @Test
    public void testTouchOffsetSetOnDownAndHeldAcrossMoves() {
        showBarAndClear();

        motion(MotionEvent.ACTION_DOWN);
        verify(mDelegate).setTouchOffsetY(-MAX_INSET);
        clearInvocations(mDelegate);

        mController.setInsets(40, MAX_INSET);
        motion(MotionEvent.ACTION_MOVE);
        motion(MotionEvent.ACTION_UP);
        verify(mDelegate).setTopVisualInset(40);
        verify(mDelegate, never()).setTouchOffsetY(anyInt());

        clearInvocations(mDelegate);
        motion(MotionEvent.ACTION_DOWN);
        verify(mDelegate).setTouchOffsetY(-40);
        mController.setInsets(20, MAX_INSET);
        motion(MotionEvent.ACTION_DOWN);
        verify(mDelegate).setTouchOffsetY(-20);
    }

    @Test
    public void testInputOffsetSetOnHoverScrollAndDrag() {
        showBarAndClear();

        motion(MotionEvent.ACTION_HOVER_ENTER);
        motion(MotionEvent.ACTION_HOVER_MOVE);
        motion(MotionEvent.ACTION_SCROLL);
        mController.onDragEvent();
        verify(mDelegate, times(4)).setTouchOffsetY(-MAX_INSET);

        clearInvocations(mDelegate);
        motion(MotionEvent.ACTION_HOVER_EXIT);
        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void testCallbacksWithoutBarDoNothing() {
        motion(MotionEvent.ACTION_DOWN);
        motion(MotionEvent.ACTION_HOVER_MOVE);
        motion(MotionEvent.ACTION_SCROLL);
        mController.onDragEvent();
        mController.setInFullscreen(true);
        mController.setInFullscreen(false);
        mController.onWebContentsChanged();

        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void testFullscreenHidesBarAndBringsItBack() {
        showBarAndClear();

        mController.setInFullscreen(true);
        assertEquals(0, mController.getTopControlsHeight());
        assertEquals(0, mController.getVisualInset());
        verify(mDelegate).onTopInsetsLayoutChanged();
        verify(mDelegate).setTopVisualInset(0);
        clearInvocations(mDelegate);

        motion(MotionEvent.ACTION_DOWN);
        verify(mDelegate).setTouchOffsetY(0);
        clearInvocations(mDelegate);

        mController.setInsets(0, 0);
        mController.setInsets(40, MAX_INSET);
        verifyNoMoreInteractions(mDelegate);

        mController.setInFullscreen(false);
        assertEquals(MAX_INSET, mController.getTopControlsHeight());
        assertEquals(40, mController.getVisualInset());
        assertTrue(mController.controlsResizeView());
        verify(mDelegate).onTopInsetsLayoutChanged();
        verify(mDelegate).setTopVisualInset(40);
        clearInvocations(mDelegate);

        motion(MotionEvent.ACTION_DOWN);
        verify(mDelegate).setTouchOffsetY(-40);
    }

    @Test
    public void testBarLaidOutWhileFullscreenShowsAfterwards() {
        mController.setInFullscreen(true);
        mController.setInsets(MAX_INSET, MAX_INSET);
        assertEquals(0, mController.getTopControlsHeight());
        assertEquals(0, mController.getVisualInset());
        verifyNoMoreInteractions(mDelegate);

        mController.setInFullscreen(false);
        assertEquals(MAX_INSET, mController.getTopControlsHeight());
        assertEquals(MAX_INSET, mController.getVisualInset());
        verify(mDelegate).onTopInsetsLayoutChanged();
        verify(mDelegate).setTopVisualInset(MAX_INSET);
    }

    @Test
    public void testWebContentsChangePassesBarOnAgain() {
        showBarAndClear();
        mController.setInsets(40, MAX_INSET);
        clearInvocations(mDelegate);

        mController.onWebContentsChanged();

        verify(mDelegate).onTopInsetsLayoutChanged();
        verify(mDelegate).setTopVisualInset(40);
        verifyNoMoreInteractions(mDelegate);

        clearInvocations(mDelegate);
        motion(MotionEvent.ACTION_DOWN);
        verify(mDelegate).setTouchOffsetY(-40);
    }
}
