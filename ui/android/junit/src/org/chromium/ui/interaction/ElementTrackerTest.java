// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.interaction;

import static org.hamcrest.MatcherAssert.assertThat;
import static org.hamcrest.Matchers.containsInAnyOrder;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNull;
import static org.mockito.Mockito.anyString;
import static org.mockito.Mockito.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.graphics.Rect;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link ElementTracker}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ElementTrackerTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private @Mock ElementTrackerListener mListener;
    private static final String NATIVE_ID = "nativeId";
    private static final String NATIVE_ID_2 = "nativeId2";
    private static final String SECONDARY_ID = "secondaryId";
    private static final String CUSTOM_EVENT = "customEvent";

    private Activity mActivity;
    private Activity mActivity2;

    @Before
    public void setUp() {
        mActivity =
                Robolectric.buildActivity(Activity.class).create().start().resume().visible().get();
        mActivity2 =
                Robolectric.buildActivity(Activity.class).create().start().resume().visible().get();
    }

    @After
    public void tearDown() {
        ElementTracker.clearInstanceForTesting();
    }

    @Test
    public void getElement() {
        ElementTracker.getInstance().addElementTrackerListener(mListener);

        assertNull(
                ElementTracker.getInstance()
                        .getElement(NATIVE_ID, SECONDARY_ID, /* requireVisible= */ true));
        assertNull(
                ElementTracker.getInstance()
                        .getElement(NATIVE_ID, SECONDARY_ID, /* requireVisible= */ false));
        TestTrackedElement el =
                new TestTrackedElement(
                        NATIVE_ID,
                        SECONDARY_ID,
                        mActivity,
                        /* initiallyAttached= */ false,
                        /* initiallyVisible= */ false);
        assertNotEquals(
                el,
                ElementTracker.getInstance()
                        .getElement(NATIVE_ID, SECONDARY_ID, /* requireVisible= */ true));
        assertNotEquals(
                el,
                ElementTracker.getInstance()
                        .getElement(NATIVE_ID, SECONDARY_ID, /* requireVisible= */ false));
        el.setAttachedToWindow(true);
        verify(mListener).onTrackedElementRegistered(el);
        assertNotEquals(
                el,
                ElementTracker.getInstance()
                        .getElement(NATIVE_ID, SECONDARY_ID, /* requireVisible= */ true));
        assertEquals(
                el,
                ElementTracker.getInstance()
                        .getElement(NATIVE_ID, SECONDARY_ID, /* requireVisible= */ false));
        el.setFrameworkVisible(true, /* sendUpdate= */ true);
        verify(mListener).onTrackedElementVisibilityChanged(el, true);
        assertEquals(
                el,
                ElementTracker.getInstance()
                        .getElement(NATIVE_ID, SECONDARY_ID, /* requireVisible= */ true));
        assertEquals(
                el,
                ElementTracker.getInstance()
                        .getElement(NATIVE_ID, SECONDARY_ID, /* requireVisible= */ false));
        el.setAttachedToWindow(false);
        verify(mListener).onTrackedElementVisibilityChanged(el, false);
        verify(mListener).onTrackedElementUnregistering(el);
        assertNotEquals(
                el,
                ElementTracker.getInstance()
                        .getElement(NATIVE_ID, SECONDARY_ID, /* requireVisible= */ true));
        assertNotEquals(
                el,
                ElementTracker.getInstance()
                        .getElement(NATIVE_ID, SECONDARY_ID, /* requireVisible= */ false));
        assertNull(
                ElementTracker.getInstance()
                        .getElement(NATIVE_ID, SECONDARY_ID, /* requireVisible= */ true));
        assertNull(
                ElementTracker.getInstance()
                        .getElement(NATIVE_ID, SECONDARY_ID, /* requireVisible= */ false));

        ElementTracker.getInstance().removeElementTrackerListener(mListener);

        verify(mListener, never()).onTrackedElementActivated(el);
        verify(mListener, never()).onTrackedElementCustomEvent(eq(el), anyString());
    }

    @Test
    public void notifyEvents() {
        ElementTracker.getInstance().addElementTrackerListener(mListener);

        TestTrackedElement el =
                new TestTrackedElement(
                        NATIVE_ID,
                        SECONDARY_ID,
                        mActivity,
                        /* initiallyAttached= */ true,
                        /* initiallyVisible= */ true);
        verify(mListener).onTrackedElementRegistered(el);
        assertEquals(
                ElementTracker.getInstance().getWindowTreeIdForTesting(mActivity),
                el.getWindowTreeId());
        verify(mListener).onTrackedElementVisibilityChanged(el, true);
        el.sendActivatedEvent();
        verify(mListener).onTrackedElementActivated(el);
        el.sendCustomEvent(CUSTOM_EVENT);
        verify(mListener).onTrackedElementCustomEvent(el, CUSTOM_EVENT);
        el.setAttachedToWindow(false);
        verify(mListener).onTrackedElementVisibilityChanged(el, false);
        verify(mListener).onTrackedElementUnregistering(el);

        ElementTracker.getInstance().removeElementTrackerListener(mListener);
    }

    @Test
    public void respondToHierarchyEvents() {
        ElementTracker.getInstance().addElementTrackerListener(mListener);

        TestTrackedElement el =
                new TestTrackedElement(
                        NATIVE_ID,
                        SECONDARY_ID,
                        mActivity,
                        /* initiallyAttached= */ true,
                        /* initiallyVisible= */ false);
        verify(mListener).onTrackedElementRegistered(el);
        assertEquals(
                ElementTracker.getInstance().getWindowTreeIdForTesting(mActivity),
                el.getWindowTreeId());
        el.setFrameworkVisible(true, /* sendUpdate= */ false);
        verify(mListener, never()).onTrackedElementVisibilityChanged(el, true);
        ElementTracker.getInstance().onGlobalLayout();
        verify(mListener).onTrackedElementVisibilityChanged(el, true);
        el.setFrameworkVisible(false, /* sendUpdate= */ false);
        verify(mListener, never()).onTrackedElementVisibilityChanged(el, false);
        ElementTracker.getInstance().onGlobalLayout();
        verify(mListener).onTrackedElementVisibilityChanged(el, false);
        el.setAttachedToWindow(false);
        verify(mListener).onTrackedElementUnregistering(el);

        ElementTracker.getInstance().removeElementTrackerListener(mListener);
    }

    @Test
    public void elementCanBeReAdded() {
        ElementTracker.getInstance().addElementTrackerListener(mListener);

        TestTrackedElement el =
                new TestTrackedElement(
                        NATIVE_ID,
                        SECONDARY_ID,
                        mActivity,
                        /* initiallyAttached= */ true,
                        /* initiallyVisible= */ false);
        var inOrder = Mockito.inOrder(mListener);
        inOrder.verify(mListener).onTrackedElementRegistered(el);
        el.setFrameworkVisible(true, /* sendUpdate= */ false);
        ElementTracker.getInstance().onGlobalLayout();
        inOrder.verify(mListener).onTrackedElementVisibilityChanged(el, true);
        el.setAttachedToWindow(false);
        inOrder.verify(mListener).onTrackedElementVisibilityChanged(el, false);
        inOrder.verify(mListener).onTrackedElementUnregistering(el);
        el.setAttachedToWindow(true);
        inOrder.verify(mListener).onTrackedElementRegistered(el);
        inOrder.verify(mListener).onTrackedElementVisibilityChanged(el, true);

        ElementTracker.getInstance().removeElementTrackerListener(mListener);
    }

    @Test
    public void multipleElements() {
        ElementTracker.getInstance().addElementTrackerListener(mListener);
        TestTrackedElement el1 =
                new TestTrackedElement(
                        NATIVE_ID,
                        SECONDARY_ID,
                        mActivity,
                        /* initiallyAttached= */ true,
                        /* initiallyVisible= */ true);
        verify(mListener).onTrackedElementRegistered(el1);
        assertNotEquals(WindowTreeId.INVALID_ID, el1.getWindowTreeId());
        assertEquals(
                ElementTracker.getInstance().getWindowTreeIdForTesting(mActivity),
                el1.getWindowTreeId());
        verify(mListener).onTrackedElementVisibilityChanged(el1, true);
        TestTrackedElement el2 =
                new TestTrackedElement(
                        NATIVE_ID,
                        null,
                        mActivity,
                        /* initiallyAttached= */ true,
                        /* initiallyVisible= */ true);
        verify(mListener).onTrackedElementRegistered(el2);
        assertNotEquals(WindowTreeId.INVALID_ID, el2.getWindowTreeId());
        assertEquals(el1.getWindowTreeId(), el2.getWindowTreeId());
        assertEquals(
                ElementTracker.getInstance().getWindowTreeIdForTesting(mActivity),
                el2.getWindowTreeId());
        verify(mListener).onTrackedElementVisibilityChanged(el2, true);

        assertThat(
                ElementTracker.getInstance().getElements(NATIVE_ID, /* requireVisible= */ true),
                containsInAnyOrder(el1, el2));

        el2.setFrameworkVisible(false, true);

        assertThat(
                ElementTracker.getInstance().getElements(NATIVE_ID, /* requireVisible= */ false),
                containsInAnyOrder(el1, el2));
        assertThat(
                ElementTracker.getInstance().getElements(NATIVE_ID, /* requireVisible= */ true),
                containsInAnyOrder(el1));

        ElementTracker.getInstance().removeElementTrackerListener(mListener);
    }

    @Test
    public void multipleContexts() {
        ElementTracker.getInstance().addElementTrackerListener(mListener);
        TestTrackedElement el1 =
                new TestTrackedElement(
                        NATIVE_ID,
                        SECONDARY_ID,
                        mActivity,
                        /* initiallyAttached= */ true,
                        /* initiallyVisible= */ true);
        verify(mListener).onTrackedElementRegistered(el1);
        assertNotEquals(WindowTreeId.INVALID_ID, el1.getWindowTreeId());
        assertEquals(
                ElementTracker.getInstance().getWindowTreeIdForTesting(mActivity),
                el1.getWindowTreeId());
        verify(mListener).onTrackedElementVisibilityChanged(el1, true);
        TestTrackedElement el2 =
                new TestTrackedElement(
                        NATIVE_ID,
                        null,
                        mActivity2,
                        /* initiallyAttached= */ true,
                        /* initiallyVisible= */ true);
        verify(mListener).onTrackedElementRegistered(el2);
        assertNotEquals(WindowTreeId.INVALID_ID, el2.getWindowTreeId());
        assertNotEquals(el1.getWindowTreeId(), el2.getWindowTreeId());
        assertEquals(
                ElementTracker.getInstance().getWindowTreeIdForTesting(mActivity2),
                el2.getWindowTreeId());
        verify(mListener).onTrackedElementVisibilityChanged(el2, true);

        assertThat(
                ElementTracker.getInstance().getElements(NATIVE_ID, /* requireVisible= */ false),
                containsInAnyOrder(el1, el2));

        ElementTracker.getInstance().removeElementTrackerListener(mListener);
    }

    @Test
    public void replayOnConnect() {
        TestTrackedElement el1 =
                new TestTrackedElement(
                        NATIVE_ID,
                        SECONDARY_ID,
                        mActivity,
                        /* initiallyAttached= */ true,
                        /* initiallyVisible= */ true);
        TestTrackedElement el2 =
                new TestTrackedElement(
                        NATIVE_ID_2,
                        null,
                        mActivity,
                        /* initiallyAttached= */ true,
                        /* initiallyVisible= */ false);
        ElementTracker.getInstance().addElementTrackerListener(mListener);
        verify(mListener).onTrackedElementRegistered(el1);
        verify(mListener).onTrackedElementRegistered(el2);
    }

    @Test
    public void boundsInScreen() {
        ElementTracker.getInstance().addElementTrackerListener(mListener);
        TestTrackedElement el1 =
                new TestTrackedElement(
                        NATIVE_ID,
                        SECONDARY_ID,
                        mActivity,
                        /* initiallyAttached= */ true,
                        /* initiallyVisible= */ true);
        var rect = new Rect(3, 5, 7, 11);
        el1.setBoundsRect(rect);
        assertEquals(
                rect,
                ElementTracker.getInstance()
                        .getElementBoundsInScreen(
                                el1.getNativeIdentifier(), el1.getSecondaryIdentifier()));
    }

    @Test
    public void forceElementVisibilityForTesting() {
        ElementTracker.getInstance().addElementTrackerListener(mListener);
        TestTrackedElement el1 =
                new TestTrackedElement(
                        NATIVE_ID,
                        SECONDARY_ID,
                        mActivity,
                        /* initiallyAttached= */ true,
                        /* initiallyVisible= */ false);
        verify(mListener).onTrackedElementRegistered(el1);
        assertEquals(
                null,
                ElementTracker.getInstance()
                        .getElement(NATIVE_ID, SECONDARY_ID, /* requireVisible= */ true));
        ElementTracker.getInstance().setForceElementVisibilityForTesting(NATIVE_ID, true);
        verify(mListener).onTrackedElementVisibilityChanged(el1, true);
        assertEquals(
                el1,
                ElementTracker.getInstance()
                        .getElement(NATIVE_ID, SECONDARY_ID, /* requireVisible= */ true));
        ElementTracker.getInstance().setForceElementVisibilityForTesting(NATIVE_ID, false);
        verify(mListener).onTrackedElementVisibilityChanged(el1, false);
        assertEquals(
                null,
                ElementTracker.getInstance()
                        .getElement(NATIVE_ID, SECONDARY_ID, /* requireVisible= */ true));
    }
}
