// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.interaction;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.os.Looper;
import android.view.View;
import android.widget.FrameLayout;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.shadows.ShadowChoreographer;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link TrackedElementViews}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TrackedElementViewsTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private @Mock ElementTrackerListener mListener;
    private static final String NATIVE_ID = "nativeId";
    private static final String NATIVE_ID2 = "nativeId2";

    private Activity mActivity;
    private FrameLayout mContent;

    @Before
    public void setUpTest() {
        mActivity =
                Robolectric.buildActivity(Activity.class).create().start().resume().visible().get();

        mContent = new FrameLayout(mActivity);
        mContent.setVisibility(View.VISIBLE);
        mActivity.setContentView(mContent);

        ElementTracker.getInstance().addElementTrackerListener(mListener);
    }

    @After
    public void tearDown() {
        ElementTracker.getInstance().removeElementTrackerListener(mListener);
        ElementTracker.clearInstanceForTesting();
    }

    /** Ensure that at least one Android Views tree layout is performed. */
    private void runLayouts() {
        Shadows.shadowOf(Looper.getMainLooper()).idleFor(ShadowChoreographer.getFrameDelay());
    }

    private boolean isElementRegistered(String id) {
        return !ElementTracker.getInstance().getElements(id, false).isEmpty();
    }

    @Test
    public void setElementIdentifier_AfterAddAndVisible() {
        View view = new View(mActivity);
        view.setVisibility(View.VISIBLE);
        mContent.addView(view);
        TrackedElementViews.setTrackedElementIdentifier(view, NATIVE_ID);
        final TrackedElement el = TrackedElementViews.getFromView(view);
        assertNotNull(el);
        verify(mListener).onTrackedElementVisibilityChanged(el, true);
        assertNotEquals(0, el.getWindowTreeId());
        assertEquals(
                ElementTracker.getInstance().getWindowTreeIdForTesting(mActivity),
                el.getWindowTreeId());
        mContent.removeAllViews();
        verify(mListener).onTrackedElementVisibilityChanged(el, false);
    }

    @Test
    public void setElementIdentifier_BeforeAddAfterVisible() {
        View view = new View(mActivity);
        view.setVisibility(View.VISIBLE);
        TrackedElementViews.setTrackedElementIdentifier(view, NATIVE_ID);
        final TrackedElement el = TrackedElementViews.getFromView(view);
        assertNotNull(el);
        verify(mListener, never()).onTrackedElementVisibilityChanged(el, true);
        mContent.addView(view);
        verify(mListener).onTrackedElementVisibilityChanged(el, true);
        assertNotEquals(0, el.getWindowTreeId());
        assertEquals(
                ElementTracker.getInstance().getWindowTreeIdForTesting(mActivity),
                el.getWindowTreeId());
        mContent.removeAllViews();
        verify(mListener).onTrackedElementVisibilityChanged(el, false);
    }

    @Test
    public void visibilityChangeSendsEvents() {
        View view = new View(mActivity);
        view.setVisibility(View.GONE);
        mContent.addView(view);
        TrackedElementViews.setTrackedElementIdentifier(view, NATIVE_ID);
        final TrackedElement el = TrackedElementViews.getFromView(view);
        assertNotNull(el);
        assertNotEquals(0, el.getWindowTreeId());
        assertEquals(
                ElementTracker.getInstance().getWindowTreeIdForTesting(mActivity),
                el.getWindowTreeId());
        verify(mListener, never()).onTrackedElementVisibilityChanged(el, true);
        view.setVisibility(View.VISIBLE);
        runLayouts();
        verify(mListener).onTrackedElementVisibilityChanged(el, true);
        view.setVisibility(View.GONE);
        runLayouts();
        verify(mListener).onTrackedElementVisibilityChanged(el, false);
        mContent.removeAllViews();
    }

    @Test
    public void nestedVisibilityChangeSendsEvents() {
        FrameLayout parent = new FrameLayout(mActivity);
        parent.setVisibility(View.VISIBLE);
        mContent.addView(parent);
        View child = new View(mActivity);
        child.setVisibility(View.VISIBLE);
        parent.addView(child);
        TrackedElementViews.setTrackedElementIdentifier(child, NATIVE_ID);
        final TrackedElement el = TrackedElementViews.getFromView(child);
        var inOrder = inOrder(mListener);
        inOrder.verify(mListener).onTrackedElementRegistered(el);
        inOrder.verify(mListener).onTrackedElementVisibilityChanged(el, true);
        assertTrue(el.isVisible());

        // Set parent to not visible.
        parent.setVisibility(View.GONE);
        runLayouts();
        inOrder.verify(mListener).onTrackedElementVisibilityChanged(el, false);
        assertFalse(el.isVisible());

        // Set parent to visible.
        parent.setVisibility(View.VISIBLE);
        runLayouts();
        inOrder.verify(mListener).onTrackedElementVisibilityChanged(el, true);
        assertTrue(el.isVisible());

        // Removing parent should result in child being unregistered.
        mContent.removeView(parent);
        inOrder.verify(mListener).onTrackedElementVisibilityChanged(el, false);
        inOrder.verify(mListener).onTrackedElementUnregistering(el);
    }

    @Test
    public void setElementIdentifier_AddAndRemoveView() {
        View view = new View(mActivity);
        view.setVisibility(View.VISIBLE);
        mContent.addView(view);
        TrackedElementViews.setTrackedElementIdentifier(view, NATIVE_ID);
        final TrackedElement el = TrackedElementViews.getFromView(view);
        assertNotNull(el);
        mContent.removeView(view);
        assertEquals(
                null,
                ElementTracker.getInstance()
                        .getElement(NATIVE_ID, el.getSecondaryIdentifier(), false));
        mContent.addView(view);
        assertEquals(
                el,
                ElementTracker.getInstance()
                        .getElement(NATIVE_ID, el.getSecondaryIdentifier(), true));
    }

    @Test
    public void setElementIdentifier_TwoViews() {
        View view1 = new View(mActivity);
        View view2 = new View(mActivity);
        view1.setVisibility(View.VISIBLE);
        view2.setVisibility(View.VISIBLE);
        mContent.addView(view1);
        mContent.addView(view2);
        TrackedElementViews.setTrackedElementIdentifier(view1, NATIVE_ID);
        TrackedElementViews.setTrackedElementIdentifier(view2, NATIVE_ID2);
        final TrackedElement el1 = TrackedElementViews.getFromView(view1);
        final TrackedElement el2 = TrackedElementViews.getFromView(view2);
        assertNotNull(el1);
        assertNotNull(el2);
        assertNotEquals(el1.getNativeIdentifier(), el2.getNativeIdentifier());
        assertNotEquals(el1.getSecondaryIdentifier(), el2.getSecondaryIdentifier());
        assertNotEquals(WindowTreeId.INVALID_ID, el1.getWindowTreeId());
        assertEquals(el1.getWindowTreeId(), el2.getWindowTreeId());
    }

    @Test
    public void clearAndSetElementIdentifier() {
        View view = new View(mActivity);
        view.setVisibility(View.VISIBLE);
        mContent.addView(view);
        TrackedElementViews.setTrackedElementIdentifier(view, NATIVE_ID);
        assertTrue(isElementRegistered(NATIVE_ID));
        TrackedElementViews.setTrackedElementIdentifier(view, null);
        assertFalse(isElementRegistered(NATIVE_ID));
        TrackedElementViews.setTrackedElementIdentifier(view, NATIVE_ID);
        assertTrue(isElementRegistered(NATIVE_ID));
    }

    @Test
    public void clearAndSetElementIdentifierAfterRemoveFromHierarchy() {
        View view = new View(mActivity);
        view.setVisibility(View.VISIBLE);
        mContent.addView(view);
        TrackedElementViews.setTrackedElementIdentifier(view, NATIVE_ID);
        final TrackedElement el = TrackedElementViews.getFromView(view);
        TrackedElementViews.setTrackedElementIdentifier(view, null);
        verify(mListener).onTrackedElementVisibilityChanged(el, false);
        verify(mListener).onTrackedElementUnregistering(el);
        mContent.removeView(view);
        assertFalse(isElementRegistered(NATIVE_ID));
        TrackedElementViews.setTrackedElementIdentifier(view, NATIVE_ID);
        assertFalse(isElementRegistered(NATIVE_ID));
        mContent.addView(view);
        assertTrue(isElementRegistered(NATIVE_ID));
        mContent.removeView(view);
        assertFalse(isElementRegistered(NATIVE_ID));
    }
}
