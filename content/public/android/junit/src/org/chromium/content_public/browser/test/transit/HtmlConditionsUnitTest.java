// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content_public.browser.test.transit;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.graphics.Rect;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.ConditionStatus.Status;
import org.chromium.base.test.transit.ConditionStatusWithResult;
import org.chromium.base.test.transit.ConditionWithResult;
import org.chromium.content_public.browser.GlobalRenderFrameHostId;
import org.chromium.content_public.browser.JavaScriptCallback;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.Visibility;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.transit.HtmlConditions.DisplayedCondition;
import org.chromium.content_public.browser.test.transit.HtmlConditions.NotDisplayedCondition;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for async polling in {@link HtmlConditions}. */
@RunWith(BaseRobolectricTestRunner.class)
public class HtmlConditionsUnitTest {
    private static final HtmlElementSpec SPEC = new HtmlElementSpec("#btn");
    private static final GlobalRenderFrameHostId FRAME_1 = new GlobalRenderFrameHostId(1, 1);
    private static final GlobalRenderFrameHostId FRAME_2 = new GlobalRenderFrameHostId(1, 2);

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private WebContents mWebContents1;
    @Mock private WebContents mWebContents2;
    @Mock private RenderFrameHost mFrame1;
    @Mock private RenderFrameHost mFrame2;

    private final List<JavaScriptCallback> mCallbacks = new ArrayList<>();
    private WebContents mCurrentWebContents;

    @Before
    public void setUp() {
        stubWebContents(mWebContents1, mFrame1, FRAME_1);
        stubWebContents(mWebContents2, mFrame2, FRAME_2);
        mCurrentWebContents = mWebContents1;
    }

    private void stubWebContents(
            WebContents wc, RenderFrameHost frame, GlobalRenderFrameHostId id) {
        when(wc.getVisibility()).thenReturn(Visibility.VISIBLE);
        when(wc.getMainFrame()).thenReturn(frame);
        when(frame.isRenderFrameLive()).thenReturn(true);
        when(frame.getGlobalRenderFrameHostId()).thenReturn(id);
        doAnswer(
                        inv -> {
                            mCallbacks.add(inv.getArgument(1));
                            return null;
                        })
                .when(wc)
                .evaluateJavaScriptForTests(anyString(), any());
    }

    @Test
    public void testDisplayed_awaitingAndFulfilled() throws Exception {
        DisplayedCondition c = new DisplayedCondition(() -> mCurrentWebContents, SPEC, false);
        assertFalse(c.shouldRunInPreCheck());
        assertTrue(c.check().isAwaiting());
        assertTrue(c.check().isAwaiting());
        assertEquals(1, mCallbacks.size());

        mCallbacks.get(0).handleJavaScriptResult("[10, 20, 30, 40]");
        ConditionStatusWithResult<Rect> result = c.resolveWithSuppliers();
        assertTrue(result.getStatus().isFulfilled());
        assertEquals(new Rect(10, 20, 40, 60), result.getResult());
    }

    @Test
    public void testDisplayed_swapDiscardsStaleCallback() throws Exception {
        DisplayedCondition c = new DisplayedCondition(() -> mCurrentWebContents, SPEC, false);
        assertTrue(c.check().isAwaiting());

        when(mWebContents1.getMainFrame()).thenReturn(mFrame2);
        assertTrue(c.check().isAwaiting());
        mCallbacks.get(0).handleJavaScriptResult("[0, 0, 10, 10]");
        assertTrue(c.check().isAwaiting());

        mCurrentWebContents = mWebContents2;
        assertTrue(c.check().isAwaiting());
        mCallbacks.get(1).handleJavaScriptResult("[0, 0, 10, 10]");
        assertTrue(c.check().isAwaiting());

        mCallbacks.get(2).handleJavaScriptResult("[1, 2, 3, 4]");
        ConditionStatusWithResult<Rect> result = c.resolveWithSuppliers();
        assertTrue(result.getStatus().isFulfilled());
        assertEquals(new Rect(1, 2, 4, 6), result.getResult());
    }

    @Test
    public void testNotDisplayed_fulfillsImmediatelyOnSwap() throws Exception {
        HtmlElement element = new HtmlElement(SPEC, () -> mCurrentWebContents);
        ConditionWithResult<Rect> enter = element.createEnterCondition();
        enter.check();
        mCallbacks.get(0).handleJavaScriptResult("[0, 0, 10, 10]");
        assertTrue(enter.check().isFulfilled());
        mCallbacks.clear();

        Condition exit = element.createExitCondition();
        when(mWebContents1.getMainFrame()).thenReturn(mFrame2);
        assertTrue(exit.check().isFulfilled());
        when(mFrame2.getGlobalRenderFrameHostId()).thenReturn(FRAME_1);
        mCurrentWebContents = mWebContents2;
        assertTrue(exit.check().isFulfilled());
        assertTrue(mCallbacks.isEmpty());
    }

    @Test
    public void testDestroyedOrHiddenWebContents() throws Exception {
        DisplayedCondition shown = new DisplayedCondition(() -> mCurrentWebContents, SPEC, false);
        NotDisplayedCondition gone =
                new NotDisplayedCondition(() -> mCurrentWebContents, SPEC, false);
        when(mWebContents1.getVisibility()).thenReturn(Visibility.HIDDEN);
        assertEquals(Status.NOT_FULFILLED, shown.check().getStatus());
        assertTrue(gone.check().isFulfilled());

        when(mWebContents1.getVisibility()).thenReturn(Visibility.VISIBLE);
        when(mWebContents1.isDestroyed()).thenReturn(true);
        assertEquals(Status.NOT_FULFILLED, shown.check().getStatus());
        assertTrue(gone.check().isFulfilled());
        verify(mWebContents1, never()).evaluateJavaScriptForTests(anyString(), any());
    }

    @Test
    public void testInViewport_insideAndOutside() throws Exception {
        DisplayedCondition shown = new DisplayedCondition(() -> mCurrentWebContents, SPEC, true);
        NotDisplayedCondition gone =
                new NotDisplayedCondition(() -> mCurrentWebContents, SPEC, true);
        assertTrue(shown.check().isAwaiting());
        assertTrue(gone.check().isAwaiting());
        mCallbacks.get(0).handleJavaScriptResult("[0, 0, 20, 20, 10, 10, 30, 30, 100, 100]");
        mCallbacks.get(1).handleJavaScriptResult("[0, 0, 20, 20, 10, 10, 30, 30, 100, 100]");
        assertTrue(shown.check().isFulfilled());
        assertEquals(Status.NOT_FULFILLED, gone.check().getStatus());

        mCallbacks.get(2).handleJavaScriptResult("[0, 0, 20, 20, 150, 10, 170, 30, 100, 100]");
        mCallbacks.get(3).handleJavaScriptResult("[0, 0, 20, 20, 150, 10, 170, 30, 100, 100]");
        assertEquals(Status.NOT_FULFILLED, shown.check().getStatus());
        assertTrue(gone.check().isFulfilled());
    }

    @Test
    public void testNoLiveMainFrame() throws Exception {
        HtmlElement element = new HtmlElement(SPEC, () -> mCurrentWebContents);
        ConditionWithResult<Rect> enter = element.createEnterCondition();
        enter.check();
        mCallbacks.get(0).handleJavaScriptResult("[0, 0, 10, 10]");
        assertTrue(enter.check().isFulfilled());
        mCallbacks.clear();

        // In-place renderer crash keeps the same GlobalRenderFrameHostId while !isRenderFrameLive.
        when(mFrame1.isRenderFrameLive()).thenReturn(false);
        DisplayedCondition shown = new DisplayedCondition(() -> mCurrentWebContents, SPEC, false);
        NotDisplayedCondition standalone =
                new NotDisplayedCondition(() -> mCurrentWebContents, SPEC, false);
        assertTrue(shown.check().isAwaiting());
        assertTrue(element.createExitCondition().check().isFulfilled());
        assertTrue(standalone.check().isFulfilled());

        when(mWebContents1.getMainFrame()).thenReturn(null);
        assertTrue(shown.check().isAwaiting());
        assertTrue(standalone.check().isFulfilled());
        assertTrue(mCallbacks.isEmpty());
    }
}
